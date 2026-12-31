// Junta portal, captura e toque. O que demora corre na fila da área de trabalho, e não no motor.
#include "screen.hpp"

#include <mutex>
#include <string>
#include <thread>
#include <utility>

#include "desktop.hpp"
#include "md/core/log.hpp"
#include "md/linux/pipewire_nodes.hpp"
#include "md/linux/portal.hpp"
#include "md/linux/screen_touch.hpp"
#include "md/linux/vault.hpp"

namespace md {
namespace {

// A primeira imagem costuma chegar em um décimo de segundo.
constexpr Micros kFirstImageLimit{500'000};
constexpr int kFirstImageAttempts = 5;
// Quando o ambiente fecha a tela, a captura às vezes falha antes de o portal avisar.
constexpr Micros kVerdictWait{500'000};

} // namespace

// Compartilhado com as tarefas ainda na fila, que podem terminar depois do objeto público.
struct LinuxScreen::Work : std::enable_shared_from_this<Work> {
    Work(ScreenCommon& shared, std::int32_t device, Events callbacks)
        : common(shared), number(device), events(std::move(callbacks)) {}
    ~Work() {
        common.desk.leave(number, [this] {
            // A captura termina antes da sessão do portal, que é quem mantém a saída.
            stopCapture();
            touch.reset();
            portal.reset();
        });
        answered();
    }

    void hold(ScreenTouch::Change change, bool ongoing) const {
        if (touch) touch->hold(change, ongoing);
    }
    [[nodiscard]] bool dismissed() {
        const std::lock_guard lock(gate);
        return !open;
    }

    // Daqui até a captura, só na fila da área de trabalho.
    void request(bool withTouch);
    [[nodiscard]] bool connect(ScreenRequest request);
    // O portal respondeu, e outro aparelho pode falar com ele.
    void answered() {
        if (PortalLine* line = std::exchange(turn, nullptr)) line->next();
    }
    void join(const std::string& output);
    // `resumable` diz se vale pausar e retomar a captura para recuperar uma imagem perdida.
    void startCapture(std::uint64_t forEpoch, bool resumable);
    [[nodiscard]] bool capture(const ScreenEncoding& encoding, std::uint64_t forEpoch,
                               bool resumable);
    // Pausa e retoma a captura, e o ambiente desenha tudo de novo. Falso quando não é a hora.
    [[nodiscard]] bool redraw(std::uint64_t forEpoch);
    // Dá ao portal a chance de dizer que alguém fechou a tela, antes de chamar isto de falha.
    void captureFailed(std::uint64_t forEpoch);
    void expectFirstImage(std::uint64_t forEpoch, int attempts);
    void stopCapture() {
        // A próxima pode ter outro tamanho, e nela o mesmo ponto do vidro cai em outro lugar.
        hold(ScreenTouch::Change::Picture, true);
        ScreenEncoder::Handle old; // destruído depois da trava: parar pode demorar
        const std::lock_guard lock(mutex);
        old.swap(encoder);
    }

    // Entrega um aviso enquanto o objeto público existir.
    template <class F>
    void notify(F&& action) {
        const std::lock_guard lock(gate);
        if (open) std::forward<F>(action)(events);
    }

    ScreenCommon& common;
    const std::int32_t number;
    const Events events;
    PortalLine* turn = nullptr; // a fila em que é a vez deste; só na da área de trabalho

    std::mutex gate; // garante que nada chegue depois de stop() ou da destruição
    bool open = true;
    std::uint64_t epoch = 0;

    std::mutex mutex;
    ScreenEncoder::Handle encoder;
    ScreenStream wanted;
    std::string source; // a saída no PipeWire, pelo número de série
    std::unique_ptr<ScreenTouch> touch;
    std::unique_ptr<PortalSession> portal; // por último: a thread dele usa os anteriores
};

// ---- Autorização ----

void LinuxScreen::Work::request(bool withTouch) {
    ScreenRequest request{withTouch, common.remember, {}};
    if (request.remember) request.token = vault::screenToken(number, withTouch);
    PortalLine& line = request.token.empty() ? common.questions : common.remembered;
    line.enter([weak = weak_from_this(), request, &line] {
        const auto work = weak.lock();
        if (!work || !work->connect(request)) return false;
        work->turn = &line;
        return true;
    });
}

bool LinuxScreen::Work::connect(ScreenRequest request) {
    const bool withTouch = request.touch;
    PortalSession::Events answers;
    answers.granted = [this, withTouch](ScreenGrant grant) {
        // Lembrar uma resposta sem o toque impediria a pessoa de permiti-lo depois.
        const bool complete = !withTouch || grant.eis.valid();
        std::string serial = serialOf(grant.node);
        {
            // A resposta pode chegar no instante em que a tela é dispensada.
            const std::lock_guard lock(gate);
            if (!open) return;
            source = std::move(serial);
            if (grant.eis.valid()) {
                touch = ScreenTouch::open(std::move(grant.eis), grant.mappingId, [](bool ready) {
                    log::debug("toque", "região pronta: {}", ready);
                });
            }
            common.desktop.post([work = shared_from_this(), output = grant.mappingId] {
                work->join(output);
                work->answered();
            });
            events.opened();
        }
        if (common.remember) {
            vault::keepScreenToken(number, withTouch, complete ? grant.token : "");
        }
    };
    const auto closed = [this](Reason reason) {
        common.desktop.post([weak = weak_from_this()] {
            if (const auto work = weak.lock()) work->answered();
        });
        notify([&](const Events& e) { e.closed(reason); });
    };
    answers.failed = closed;
    // Encerrada pelo ambiente: a pessoa clicou em parar no indicador do sistema.
    answers.revoked = [closed] { closed(Reason::Revoked); };
    const std::lock_guard lock(gate);
    if (!open) return false; // dispensada enquanto esperava na fila
    portal = std::make_unique<PortalSession>(std::move(request), std::move(answers));
    return true;
}

void LinuxScreen::Work::join(const std::string& output) {
    Desk::Screen screen;
    // O portal do KDE diz o nome da saída. O do GNOME usa outro, que só serve ao toque.
    if (!runningOn("GNOME")) screen.output = output;
    screen.hold = [this](bool ongoing) { hold(ScreenTouch::Change::Placement, ongoing); };
    screen.arranged = [this](const Arrangement& result) {
        notify([&](const Events& e) { e.arranged(result); });
    };
    screen.dismissed = [this] { return dismissed(); };
    common.desk.join(number, std::move(screen));
}

// ---- Captura ----

// Sempre que a outra tela muda, o GNOME manda um quadro vazio por esta, e ele apaga o cheio que
// ainda não foi lido. O remédio troca o dispositivo de toque: espera os dedos saírem, e os toques
// seguintes esperam por ele.
bool LinuxScreen::Work::redraw(std::uint64_t forEpoch) {
    const auto current = [this, forEpoch] { return open && epoch == forEpoch; };
    const std::lock_guard lock(gate);
    if (!current() || (touch && !touch->suspend())) return false;
    // Quem dispensa a tela entra nesta mesma fila depois: este objeto ainda existirá.
    common.desktop.post([this, current, forEpoch] {
        const auto replaced = [&] {
            const std::lock_guard again(gate);
            return !current() || !encoder;
        };
        using Answer = ScreenEncoder::Answer;
        const Answer answer = replaced() ? Answer::Image : encoder->refresh();
        if (touch) touch->resume(answer == Answer::Image);
        if (answer != Answer::Stalled) return;
        // Abrir de novo também traz a imagem. Sem o remédio, isto não se repete.
        log::warn("tela", "a captura não voltou a andar e será aberta de novo");
        stopCapture();
        startCapture(forEpoch, false);
    });
    return true;
}

void LinuxScreen::Work::captureFailed(std::uint64_t forEpoch) {
    common.desktop.postAfter(kVerdictWait, [weak = weak_from_this(), forEpoch] {
        const auto work = weak.lock();
        if (!work) return;
        const std::lock_guard lock(work->gate);
        if (work->open && work->epoch == forEpoch) work->events.closed(Reason::Internal);
    });
}

// O quadro vazio também apaga a primeira imagem. Sem ela a captura não tem o que repetir, e é das
// repetições que sairia o aviso de que falta uma.
void LinuxScreen::Work::expectFirstImage(std::uint64_t forEpoch, int attempts) {
    common.desktop.postAfter(kFirstImageLimit, [weak = weak_from_this(), forEpoch, attempts] {
        const auto work = weak.lock();
        if (!work || !work->encoder || work->encoder->started()) return;
        (void)work->redraw(forEpoch);
        if (attempts > 1) work->expectFirstImage(forEpoch, attempts - 1);
    });
}

void LinuxScreen::Work::startCapture(std::uint64_t forEpoch, bool resumable) {
    ScreenEncoding encoding;
    {
        const std::lock_guard lock(mutex);
        encoding = {wanted.display, wanted.video, wanted.fps, wanted.bitrate};
    }
    {
        const std::lock_guard lock(gate);
        if (!open || epoch != forEpoch) return; // já foi substituída enquanto esperava na fila
    }
    common.desk.open(number, encoding.display,
                     [&] { return capture(encoding, forEpoch, resumable); });
}

bool LinuxScreen::Work::capture(const ScreenEncoding& encoding, std::uint64_t forEpoch,
                                bool resumable) {
    const auto current = [this, forEpoch] { return open && epoch == forEpoch; };
    // A saída assume o tamanho novo só quando a captura se conecta, e a primeira imagem prova isso.
    hold(ScreenTouch::Change::Picture, true);
    ScreenEncoder::Events callbacks;
    callbacks.frame = [this, current, first = true](Bytes&& data, Micros captured,
                                                    bool keyframe) mutable {
        const std::lock_guard lock(gate);
        if (!current()) return;
        if (std::exchange(first, false)) hold(ScreenTouch::Change::Picture, false);
        events.frame(std::move(data), captured, keyframe);
    };
    callbacks.congested = [this, current] {
        const std::lock_guard lock(gate);
        return !current() || events.congested();
    };
    callbacks.failed = [this, forEpoch] { captureFailed(forEpoch); };
    callbacks.dismissed = [this] { return dismissed(); };
    if (resumable) callbacks.refreshNeeded = [this, forEpoch] { return redraw(forEpoch); };
    auto opened = ScreenEncoder::start(source, *common.codec, encoding, callbacks);
    if (!opened) {
        const std::lock_guard lock(gate);
        if (!current()) return false; // dispensada enquanto abria
        // O GStreamer desiste em silêncio quando o PipeWire não começa a entregar imagens.
        log::error("tela", "a captura da tela virtual não começou");
        captureFailed(forEpoch);
        return false;
    }
    const std::lock_guard lock(mutex);
    // Ajustes de qualidade pedidos enquanto a captura abria.
    if (wanted.video != encoding.video || wanted.fps != encoding.fps) {
        opened->setVideo(wanted.video, wanted.fps);
    }
    if (wanted.bitrate != encoding.bitrate) opened->setBitrate(wanted.bitrate);
    encoder = std::move(opened);
    if (resumable) expectFirstImage(forEpoch, kFirstImageAttempts);
    return true;
}

// ---- Objeto público ----

LinuxScreen::LinuxScreen(ScreenCommon& common, std::int32_t number, bool withTouch, Events events)
    : work_(std::make_shared<Work>(common, number, std::move(events))) {
    common.desktop.post([work = work_, withTouch] { work->request(withTouch); });
}

LinuxScreen::~LinuxScreen() {
    stop();
    {
        const std::lock_guard lock(work_->gate);
        work_->open = false;
    }
    ThreadExecutor& desktop = work_->common.desktop;
    desktop.post([work = std::move(work_)]() mutable { work.reset(); });
}

void LinuxScreen::start(const ScreenStream& stream) {
    stop();
    std::uint64_t epoch = 0;
    {
        const std::lock_guard lock(work_->gate);
        epoch = work_->epoch;
    }
    {
        const std::lock_guard lock(work_->mutex);
        work_->wanted = stream;
    }
    work_->common.desktop.post(
        [work = work_, epoch] { work->startCapture(epoch, runningOn("GNOME")); });
}

void LinuxScreen::stop() {
    {
        const std::lock_guard lock(work_->gate);
        ++work_->epoch;
    }
    work_->common.desktop.post([work = work_] { work->stopCapture(); });
}

void LinuxScreen::setVideo(Size video, std::int32_t fps) {
    const std::lock_guard lock(work_->mutex);
    if (work_->wanted.video == video && work_->wanted.fps == fps) return;
    work_->wanted.video = video;
    work_->wanted.fps = fps;
    if (work_->encoder) work_->encoder->setVideo(video, fps);
}

void LinuxScreen::setBitrate(std::uint32_t bps) {
    const std::lock_guard lock(work_->mutex);
    if (work_->wanted.bitrate == bps) return;
    work_->wanted.bitrate = bps;
    if (work_->encoder) work_->encoder->setBitrate(bps);
}

void LinuxScreen::requestKeyframe() {
    const std::lock_guard lock(work_->mutex);
    if (work_->encoder) work_->encoder->forceKeyframe();
}

double LinuxScreen::encodeLoad() const {
    const std::lock_guard lock(work_->mutex);
    return work_->encoder ? work_->encoder->load() : 0.0;
}

TouchInjector* LinuxScreen::touch() {
    return work_->touch.get();
}

void LinuxScreen::arrange(const Placement& placement) {
    work_->common.desktop.post(
        [work = work_, placement] { work->common.desk.arrange(work->number, placement); });
}

std::optional<Placement> LinuxScreen::placement() {
    return work_->common.desk.placement(work_->number);
}

} // namespace md
