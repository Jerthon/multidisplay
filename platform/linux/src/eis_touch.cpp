// Os contatos só valem na região da tela virtual, nunca nos monitores da pessoa.
#include "md/linux/eis_touch.hpp"

#include <algorithm>
#include <utility>

#include <libei.h>
#include <poll.h>
#include <sys/eventfd.h>

#include "dbus.hpp"
#include "desktop.hpp"
#include "md/core/log.hpp"
#include "md/core/viewport.hpp"

namespace md {
namespace {

// O GNOME entrega os toques às janelas uma vez por quadro da tela, sem separar o que veio no mesmo
// quadro. Com "encostou" e "soltou" juntos, programas em Qt guardam um dedo preso para sempre. O KDE
// separa cada mudança.
constexpr Micros kFrame{17'000};
// O dispositivo novo é anunciado antes da imagem, mas por outro caminho. Sem ela, o ambiente pode
// nem ter chegado à troca.
constexpr Micros kReplacement{200'000};
constexpr Micros kLateReplacement{5'000'000};
// Um ambiente que não responde não segura para sempre quem vai mudar a tela.
constexpr Micros kDeliveryLimit{500'000};
constexpr Millis kDeliveryInterval{4};
// Enquanto falta confirmar algo, de quanto em quanto tempo olhar, e quanto esperar cada resposta.
constexpr int kConfirmMs = 2;
constexpr std::uint64_t kAnswerLimitUs = 100'000;

// Quem responde é o mesmo laço do GNOME que entrega os toques, então um GNOME congelado não responde.
bool gnomeAnswers(sd_bus* bus) {
    constexpr const char* kService = "org.gnome.Mutter.DisplayConfig";
    return dbus::numberProperty(bus, kService, "/org/gnome/Mutter/DisplayConfig", kService,
                                "PowerSaveMode")
        .has_value();
}

} // namespace

EisTouch::EisTouch(UniqueFd channel, std::string mappingId, Changed changed)
    : mappingId_(std::move(mappingId)), merges_(runningOn("GNOME")), changed_(std::move(changed)),
      wake_(::eventfd(0, EFD_CLOEXEC)), context_(ei_new_sender(nullptr)) {
    ei_configure_name(context_, "MultiDisplay");
    // A libei acusa como erro soltar um dedo cujo dispositivo o ambiente acabou de remover, o que
    // acontece sempre que a tela gira ou muda de lugar no meio de um gesto.
    ei_log_set_handler(context_, [](ei*, ei_log_priority, const char* message, ei_log_context*) {
        log::debug("toque", "libei: {}", message);
    });
    // A biblioteca assume a posse do descritor.
    if (ei_setup_backend_fd(context_, channel.release()) != 0) {
        log::warn("toque", "o canal de entrada do ambiente não respondeu");
    }
    thread_ = std::thread([this] { run(); });
}

EisTouch::~EisTouch() {
    stopping_ = true;
    ::eventfd_write(wake_.get(), 1);
    thread_.join();
    release();
    ei_unref(context_);
}

// Avisa quando a região aparece ou some, que é quando o toque passa a funcionar ou deixa de servir.
void EisTouch::run() {
    const dbus::Bus bus = merges_ ? dbus::openUser() : dbus::Bus{};
    if (bus) sd_bus_set_method_call_timeout(bus.get(), kAnswerLimitUs);
    pollfd set[2] = {{ei_get_fd(context_), POLLIN, 0}, {wake_.get(), POLLIN, 0}};
    while (true) {
        poll(set, 2, confirm(bus.get()));
        if (set[1].revents != 0) {
            eventfd_t ignored = 0;
            ::eventfd_read(wake_.get(), &ignored);
        }
        if (stopping_) return;
        const bool before = region().has_value();
        dispatch();
        const bool after = region().has_value();
        if (before != after) changed_(after);
        if ((set[0].revents & (POLLHUP | POLLERR)) != 0) {
            if (after) changed_(false);
            return;
        }
    }
}

void EisTouch::dispatch() {
    const std::lock_guard lock(mutex_);
    ei_dispatch(context_);
    while (ei_event* event = ei_get_event(context_)) {
        ei_device* device = ei_event_get_device(event);
        switch (ei_event_get_type(event)) {
        case EI_EVENT_SEAT_ADDED:
            ei_seat_bind_capabilities(ei_event_get_seat(event), EI_DEVICE_CAP_TOUCH, nullptr);
            break;
        case EI_EVENT_DEVICE_ADDED:
            if (device_ == nullptr && ei_device_has_capability(device, EI_DEVICE_CAP_TOUCH)) {
                adopt(device);
            }
            break;
        case EI_EVENT_DEVICE_RESUMED:
            if (device == device_) {
                ei_device_start_emulating(device_, ++sequence_);
                emulating_ = true;
            }
            break;
        case EI_EVENT_DEVICE_PAUSED:
            // O compositor já descartou os contatos deste dispositivo.
            if (device == device_) emulating_ = false;
            break;
        case EI_EVENT_DEVICE_REMOVED:
            if (device == device_) release();
            break;
        case EI_EVENT_DISCONNECT: release(); break;
        default: break;
        }
        ei_event_unref(event);
    }
}

// Só serve a região ligada à nossa saída por `mappingId_`. As outras são os monitores da pessoa.
void EisTouch::adopt(ei_device* device) {
    for (std::size_t i = 0; ei_region* region = ei_device_get_region(device, i); ++i) {
        const char* id = ei_region_get_mapping_id(region);
        if (id == nullptr || mappingId_ != id) continue;
        device_ = ei_device_ref(device);
        region_ = RectF{static_cast<double>(ei_region_get_x(region)),
                        static_cast<double>(ei_region_get_y(region)),
                        static_cast<double>(ei_region_get_width(region)),
                        static_cast<double>(ei_region_get_height(region))};
        return;
    }
}

void EisTouch::release() {
    for (ei_touch*& touch : touches_) {
        if (touch != nullptr) ei_touch_unref(std::exchange(touch, nullptr));
    }
    region_.reset();
    emulating_ = false;
    if (device_ != nullptr) ei_device_unref(std::exchange(device_, nullptr));
}

// Confirma as mudanças que o ambiente já entregou e devolve quando olhar de novo. Um tempo fixo não
// basta: ele pode congelar entre ler o toque e entregá-lo. Só vale a resposta a uma pergunta feita
// depois do quadro da entrega. O `ei_ping` não serve para perguntar: ele derruba o GNOME Shell
// quando a tela se fecha antes da resposta.
int EisTouch::confirm(sd_bus* bus) {
    const Micros asked = SteadyClock::instance().now();
    const auto ripe = [asked](const Receipt& receipt) {
        return receipt.pending && asked >= receipt.at + kFrame;
    };
    std::unique_lock lock(mutex_);
    if (ripe(landing_) || ripe(lifting_)) {
        lock.unlock();
        const bool answered = gnomeAnswers(bus);
        lock.lock();
        const Micros now = SteadyClock::instance().now();
        for (Receipt* receipt : {&landing_, &lifting_}) {
            if (answered && ripe(*receipt)) *receipt = {false, now};
        }
    }
    return landing_.pending || lifting_.pending ? kConfirmMs : -1;
}

// Falta ainda um quadro: num GNOME que acabou de acordar, a entrega vem logo depois da resposta.
bool EisTouch::settled(const Receipt& receipt) {
    return !receipt.pending && SteadyClock::instance().now() >= receipt.at + kFrame;
}

// Verdadeiro quando as janelas já souberam que o último dedo saiu.
bool EisTouch::delivered() const {
    const std::lock_guard lock(mutex_);
    return settled(lifting_);
}

std::optional<RectF> EisTouch::region() const {
    const std::lock_guard lock(mutex_);
    return emulating_ ? region_ : std::nullopt;
}

std::optional<PointF> EisTouch::locate(PointF normalized) const {
    if (!emulating_ || !region_) return std::nullopt;
    return toOutput(normalized, *region_);
}

void EisTouch::down(std::uint8_t id, PointF position) {
    const std::lock_guard lock(mutex_);
    const auto point = locate(position);
    const bool held = std::ranges::any_of(ongoing_, std::identity{});
    if (held || !point || touches_[id] != nullptr) return;
    touches_[id] = ei_device_touch_new(device_);
    ei_touch_down(touches_[id], point->x, point->y);
    landed_ = true;
}

void EisTouch::move(std::uint8_t id, PointF position) {
    const std::lock_guard lock(mutex_);
    const auto point = locate(position);
    if (point && touches_[id] != nullptr) ei_touch_motion(touches_[id], point->x, point->y);
}

void EisTouch::up(std::uint8_t id) {
    const std::lock_guard lock(mutex_);
    if (touches_[id] == nullptr) return;
    ei_touch_up(touches_[id]);
    ei_touch_unref(std::exchange(touches_[id], nullptr));
    lifted_ = true;
}

void EisTouch::cancel(std::uint8_t id) {
    const std::lock_guard lock(mutex_);
    if (touches_[id] == nullptr) return;
    ei_touch_cancel(touches_[id]);
    ei_touch_unref(std::exchange(touches_[id], nullptr));
    lifted_ = true;
}

void EisTouch::frame() {
    const std::lock_guard lock(mutex_);
    if (emulating_) ei_device_frame(device_, ei_now(context_));
    const bool landed = std::exchange(landed_, false);
    const bool lifted = std::exchange(lifted_, false);
    if (!merges_ || (!landed && !lifted)) return;
    const Micros now = SteadyClock::instance().now();
    if (landed) landing_ = {true, now};
    if (lifted) lifting_ = {true, now};
    ::eventfd_write(wake_.get(), 1);
}

// Enquanto a tela muda, o mesmo ponto do vidro cai em outro lugar. Os dedos são soltos e esperam.
void EisTouch::hold(Change change, bool ongoing) {
    {
        const std::lock_guard lock(mutex_);
        ongoing_[static_cast<std::size_t>(change)] = ongoing;
    }
    if (!ongoing) return;
    for (std::size_t id = 0; id < touches_.size(); ++id) cancel(static_cast<std::uint8_t>(id));
    frame();
    const Micros limit = SteadyClock::instance().now() + kDeliveryLimit;
    while (!delivered() && SteadyClock::instance().now() < limit) {
        std::this_thread::sleep_for(kDeliveryInterval);
    }
}

bool EisTouch::suspend() {
    const std::lock_guard lock(mutex_);
    const auto pressed = [](const ei_touch* touch) { return touch != nullptr; };
    if (std::ranges::any_of(touches_, pressed) || !settled(lifting_)) return false;
    suspended_ = true;
    outgoing_ = sequence_;
    return true;
}

void EisTouch::resume(bool answered) {
    const std::lock_guard lock(mutex_);
    suspended_ = false;
    replacementBy_ = SteadyClock::instance().now() + (answered ? kReplacement : kLateReplacement);
}

// Nenhum dedo de verdade sai menos de dois quadros depois de encostar: ninguém sente a espera.
bool EisTouch::ready(TouchPhase next) const {
    const std::lock_guard lock(mutex_);
    if (next != TouchPhase::Down) return settled(landing_);
    if (suspended_ || lifting_.pending) return false;
    const bool replaced = emulating_ && sequence_ != outgoing_;
    return replaced || SteadyClock::instance().now() >= replacementBy_;
}

} // namespace md
