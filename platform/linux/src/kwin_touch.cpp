// As regras daqui vêm do código do KWin 6.8: `DecorationEventFilter`, `MoveResizeFilter` e
// `GlobalShortcutFilter` em input.cpp, `TouchInputRedirection` e o plugin eis.
#include "kwin_touch.hpp"

#include <algorithm>
#include <functional>
#include <numeric>
#include <utility>

#include <poll.h>
#include <sys/eventfd.h>

namespace md {
namespace {

// Uma tela de toque ligada ao próprio computador usa os números de 0 a 9.
constexpr std::uint32_t kFirstFinger = 10;
// Longe de qualquer janela e da borda de qualquer tela: encostar e soltar aqui não clica em nada.
constexpr PointF kNowhere{-1e6, -1e6};
// Três dedos quase juntos são um gesto do próprio KWin, que toma os dedos para si e não conta à barra
// de título que eles saíram. Ele espera até 250 ms entre um dedo e o próximo.
constexpr std::size_t kGesture = 3;
constexpr Micros kGesturePause{300'000};
// Meio segundo depois de tocada na barra de título, a janela passa a acompanhar o dedo ou o mouse. Um
// cancelamento não a faz desistir, mas soltar um dedo com ela já em movimento, sim.
constexpr Micros kDragDelay{600'000};
// Encerrar uma tela não pode depender de um KWin que não responde.
constexpr Micros kPatience{3'000'000};

Micros clockNow() {
    return SteadyClock::instance().now();
}

} // namespace

// ---- Os dedos de todos ----

KwinFingers::KwinFingers(std::uint32_t first, std::uint32_t last) : left_(last - first + 1) {
    std::iota(left_.begin(), left_.end(), first);
    taken_.insert(left_.begin(), left_.end());
}

std::uint32_t KwinFingers::take() {
    const std::lock_guard lock(mutex_);
    std::uint32_t finger = kFirstFinger;
    while (!taken_.insert(finger).second) ++finger;
    return finger;
}

void KwinFingers::give(std::uint32_t finger) {
    const std::lock_guard lock(mutex_);
    taken_.erase(finger);
}

void KwinFingers::leave(std::uint32_t finger) {
    const std::lock_guard lock(mutex_);
    left_.push_back(finger);
}

std::vector<std::uint32_t> KwinFingers::takeLeft() {
    const std::lock_guard lock(mutex_);
    return std::exchange(left_, {});
}

void KwinFingers::cancelled() {
    const std::lock_guard lock(mutex_);
    ++cancellations_;
    for (const int bell : bells_) ::eventfd_write(bell, 1);
}

void KwinFingers::join(int bell) {
    const std::lock_guard lock(mutex_);
    bells_.insert(bell);
}

void KwinFingers::part(int bell) {
    const std::lock_guard lock(mutex_);
    bells_.erase(bell);
}

// ---- Os de um aparelho ----

KwinTouch::KwinTouch(UniqueFd channel, std::string mappingId, KwinFingers& fingers, Changed changed)
    : fingers_(fingers), changed_(std::move(changed)), wake_(::eventfd(0, EFD_CLOEXEC)),
      channel_(std::move(channel), std::move(mappingId)) {
    fingers_.join(wake_.get());
    thread_ = std::thread([this] { run(); });
}

KwinTouch::~KwinTouch() {
    {
        const std::lock_guard lock(mutex_);
        drop();
        leaveBy_ = clockNow() + kPatience;
    }
    ::eventfd_write(wake_.get(), 1);
    thread_.join();
    fingers_.part(wake_.get());
}

void KwinTouch::run() {
    pollfd set[2] = {{channel_.descriptor(), POLLIN, 0}, {wake_.get(), POLLIN, 0}};
    int patience = -1;
    bool open = true;
    while (open) {
        poll(set, 2, patience);
        if (set[1].revents != 0) {
            eventfd_t ignored = 0;
            ::eventfd_read(wake_.get(), &ignored);
        }
        bool before = false;
        bool after = false;
        {
            const std::lock_guard lock(mutex_);
            before = channel_.region().has_value();
            open = channel_.receive();
            after = channel_.region().has_value();
            const Micros now = clockNow();
            std::optional<Micros> next = tend(now);
            if (leaveBy_) {
                const bool settled = doubts_.empty() && leaving_.empty();
                open = open && !settled && now < *leaveBy_;
                next = std::min(next.value_or(*leaveBy_), *leaveBy_);
            }
            if (!open) abandon();
            const Micros left = std::max(next.value_or(now) - now, Micros{0});
            patience = next ? static_cast<int>(left.count() / 1000) + 1 : -1;
            // Com o ambiente parado, o resto sai quando ele voltar a ler.
            set[0].events = channel_.send() ? POLLIN : POLLIN | POLLOUT;
        }
        if (before != after) changed_(after);
    }
}

std::size_t KwinTouch::pressed() const {
    return static_cast<std::size_t>(std::ranges::count_if(
        contacts_, [](const std::optional<Contact>& contact) { return contact.has_value(); }));
}

void KwinTouch::hush(bool on) {
    if (std::exchange(hushing_, on) != on) fingers_.hush(on);
}

void KwinTouch::doubt(const Contact& contact) {
    doubts_.push_back(contact);
    probe_ = 0;
}

void KwinTouch::doubtAll() {
    for (std::optional<Contact>& contact : contacts_) {
        if (contact) doubt(*std::exchange(contact, std::nullopt));
    }
    for (const Contact& contact : std::exchange(leaving_, {})) doubt(contact);
}

void KwinTouch::drop() {
    if (pressed() == 0) return;
    for (std::optional<Contact>& contact : contacts_) {
        if (!contact) continue;
        channel_.cancel(contact->finger);
        doubt(*std::exchange(contact, std::nullopt));
    }
    hush(true); // antes da contagem, para que ninguém encoste entre as duas
    fingers_.cancelled();
}

// Leva adiante o que depende do KWin. Devolve quando olhar de novo, mesmo sem notícia dele.
std::optional<Micros> KwinTouch::tend(Micros now) {
    check(now);
    recover(now);
    // O cancelamento veio de outro aparelho, mas o KWin pode ler este canal antes. Um dedo que só
    // saísse valeria como um clique.
    const bool dead = std::ranges::any_of(contacts_, [this](const std::optional<Contact>& contact) {
        return contact && contact->since != fingers_.cancellations();
    });
    if (dead) drop();
    channel_.frame();
    if (channel_.ready()) inherit();
    return cure(now);
}

void KwinTouch::check(Micros now) {
    const auto confirmed = [this](const Contact& contact) {
        return contact.receipt <= channel_.answered();
    };
    const auto landed = [&](Contact& contact) {
        if (!contact.landed && confirmed(contact)) contact.landed = now;
    };
    for (std::optional<Contact>& contact : contacts_) {
        if (contact) landed(*contact);
    }
    std::ranges::for_each(doubts_, landed);
    const auto gone = std::ranges::partition(leaving_, std::not_fn(confirmed));
    for (Contact& contact : gone) {
        landed(contact);
        // O cancelamento de outro aparelho pode ter sido lido antes, e então o KWin não viu este fim.
        if (contact.since == fingers_.cancellations()) {
            fingers_.give(contact.finger);
        } else {
            doubt(contact);
        }
    }
    leaving_.erase(gone.begin(), gone.end());
}

// O dispositivo se foi, e o KWin pode continuar achando que os dedos dele estão encostados.
void KwinTouch::recover(Micros now) {
    if (std::exchange(losses_, channel_.losses()) == channel_.losses()) return;
    doubtAll();
    for (Contact& contact : doubts_) contact.landed = contact.landed.value_or(now);
    stranded_ = stranded_ || !doubts_.empty();
    probe_ = 0;
}

// Cuida do que outro aparelho, ou um programa que já saiu, deixou sem fim. As janelas o KWin já limpou
// quando o canal dele acabou.
void KwinTouch::inherit() {
    const std::vector<std::uint32_t> left = fingers_.takeLeft();
    if (left.empty()) return;
    for (const std::uint32_t finger : left) {
        doubt({finger, 0, channel_.nextReceipt(), std::nullopt});
    }
    channel_.ask();
}

// Mostra ao KWin o fim dos dedos em dúvida, quando a janela tocada já não puder começar a se mover.
std::optional<Micros> KwinTouch::cure(Micros now) {
    const bool pending = !doubts_.empty() && pressed() == 0;
    const bool seen = std::ranges::all_of(
        doubts_, [](const Contact& contact) { return contact.landed.has_value(); });
    if (!pending || !seen) {
        hush(pending || cured_ > channel_.answered());
        return std::nullopt;
    }
    const Micros due = *std::ranges::max(doubts_, {}, &Contact::landed).landed + kDragDelay;
    // Sem um dispositivo não há por onde mostrar, e os outros aparelhos só esperam a janela.
    hush(now < due || channel_.ready());
    if (now < due) return due;
    if (!channel_.ready()) return std::nullopt;
    // Um KWin que esteve parado trata o que chegou antes de olhar os temporizadores vencidos. A
    // resposta prova que ele já passou por isso.
    if (probe_ == 0) probe_ = channel_.ask();
    if (probe_ <= channel_.answered()) show();
    return std::nullopt;
}

void KwinTouch::show() {
    if (std::exchange(stranded_, false)) {
        // Um dedo pode ter ficado aberto em uma janela. Cancelar qualquer um limpa todos.
        channel_.down(doubts_.front().finger, kNowhere);
        channel_.cancel(doubts_.front().finger);
        fingers_.cancelled();
    }
    // Duas vezes: com uma janela em movimento, a primeira saída pode ficar com ela e não chegar à barra.
    for (int round = 0; round < 2; ++round) {
        for (const Contact& contact : doubts_) {
            channel_.down(contact.finger, kNowhere);
            channel_.up(contact.finger);
        }
    }
    for (Contact& contact : std::exchange(doubts_, {})) {
        contact.since = fingers_.cancellations();
        contact.receipt = channel_.nextReceipt();
        leaving_.push_back(contact);
    }
    cured_ = channel_.ask();
}

// O canal acabou. O que não deu para mostrar fica para outro aparelho, ou para a próxima tela.
void KwinTouch::abandon() {
    doubtAll();
    if (!doubts_.empty()) {
        for (const Contact& contact : std::exchange(doubts_, {})) fingers_.leave(contact.finger);
        // Um canal que acaba com um dedo encostado faz o KWin cancelar os de todos. O aviso também
        // chama quem vai cuidar destes.
        fingers_.cancelled();
    }
    hush(false);
}

void KwinTouch::flush() {
    channel_.frame();
    if (std::exchange(asking_, false)) channel_.ask();
    // O que não couber agora e os dedos em dúvida ficam com a thread.
    if (!channel_.send() || !doubts_.empty()) ::eventfd_write(wake_.get(), 1);
}

std::optional<RectF> KwinTouch::region() const {
    const std::lock_guard lock(mutex_);
    return channel_.region();
}

void KwinTouch::down(std::uint8_t id, PointF position) {
    const std::lock_guard lock(mutex_);
    const auto region = channel_.region();
    const auto point = region ? toOutput(position, *region) : std::nullopt;
    const std::uint32_t since = fingers_.cancellations(); // antes do silêncio: veja drop()
    const bool held = fingers_.quiet() || std::ranges::any_of(ongoing_, std::identity{});
    if (held || !point || contacts_[id]) return;
    const Micros now = clockNow();
    if (pressed() == 0) {
        hurried_ = true;
        gesture_ = false;
    } else if (now - landing_ > kGesturePause) {
        hurried_ = false;
    }
    landing_ = now;
    contacts_[id] = {fingers_.take(), since, channel_.nextReceipt(), std::nullopt};
    channel_.down(contacts_[id]->finger, *point);
    asking_ = true;
    gesture_ = gesture_ || (hurried_ && pressed() >= kGesture);
}

void KwinTouch::move(std::uint8_t id, PointF position) {
    const std::lock_guard lock(mutex_);
    const auto region = channel_.region();
    const auto point = region ? toOutput(position, *region) : std::nullopt;
    if (point && contacts_[id]) channel_.motion(contacts_[id]->finger, *point);
}

void KwinTouch::up(std::uint8_t id) {
    const std::lock_guard lock(mutex_);
    if (!contacts_[id]) return;
    Contact contact = *std::exchange(contacts_[id], std::nullopt);
    channel_.up(contact.finger);
    if (gesture_) {
        doubt(contact);
        return;
    }
    contact.receipt = channel_.nextReceipt();
    leaving_.push_back(contact);
    asking_ = true;
}

void KwinTouch::cancel(std::uint8_t id) {
    const std::lock_guard lock(mutex_);
    if (contacts_[id]) drop();
}

void KwinTouch::frame() {
    const std::lock_guard lock(mutex_);
    flush();
}

bool KwinTouch::ready(TouchPhase next) const {
    return next != TouchPhase::Down || !fingers_.quiet();
}

// Enquanto a tela muda, o mesmo ponto do vidro cai em outro lugar. Os dedos são soltos e esperam.
void KwinTouch::hold(Change change, bool ongoing) {
    const std::lock_guard lock(mutex_);
    ongoing_[static_cast<std::size_t>(change)] = ongoing;
    if (!ongoing) return;
    drop();
    flush();
}

} // namespace md
