// Junta o monitor, a captura e o toque. O que demora corre na fila da área de trabalho, e não no motor.
#include "screen.hpp"

#include <mutex>
#include <thread>
#include <utility>

#include "md/core/log.hpp"
#include "monitor.hpp"
#include "screen_encoder.hpp"
#include "screen_touch.hpp"

namespace md::win {
namespace {

// Na primeira vez, o Windows ainda prepara o monitor novo depois de o serviço responder.
constexpr Micros kDisplayLimit{15'000'000};
// Se em um segundo ele não entrou sozinho na área de trabalho, não entrará mais.
constexpr Micros kExtendAfter{1'000'000};
// O tempo que ele tem para obedecer antes de um segundo pedido, contado do começo.
constexpr Micros kExtendLimit{4'000'000};
constexpr Millis kInterval{50};

Reason reasonOf(MonitorStatus status) {
    const bool missing =
        status == MonitorStatus::DriverMissing || status == MonitorStatus::DriverTaken;
    return missing ? Reason::Unsupported : Reason::Internal;
}

} // namespace

// Compartilhado com as tarefas ainda na fila, que podem terminar depois do objeto público.
struct WindowsScreen::Work : std::enable_shared_from_this<Work> {
    Work(ScreenCommon& shared, std::int32_t device, Events callbacks)
        : common(shared), number(device), events(std::move(callbacks)) {}
    ~Work() {
        common.desk.leave(number, [this] {
            stopCapture();
            touch.reset();
            monitor.reset();
        });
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
    void startCapture(std::uint64_t forEpoch);
    // Recomeça depois de a pessoa duplicar ou estender as telas.
    void restartCapture(std::uint64_t forEpoch);
    // Verdadeiro quando a tela tem um lugar só dela na área de trabalho.
    [[nodiscard]] bool capture(const ScreenStream& stream, std::uint64_t forEpoch);
    // Espera o monitor aparecer na área de trabalho com o tamanho pedido ou, se isso foi escolhido,
    // repetindo outro.
    [[nodiscard]] std::optional<Display> settled(Size pixels, bool mirrorAllowed);
    void stopCapture() {
        hold(ScreenTouch::Change::Picture, true);
        std::unique_ptr<ScreenEncoder> old; // destruído depois da trava: parar pode demorar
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

    std::mutex gate; // garante que nada chegue depois de stop() ou da destruição
    bool open = true;
    std::uint64_t epoch = 0;

    std::mutex mutex;
    std::unique_ptr<ScreenEncoder> encoder;
    ScreenStream wanted;
    std::unique_ptr<ScreenTouch> touch;
    std::unique_ptr<VirtualMonitor> monitor;
    // Os monitores da última captura; vazio antes da primeira. Se são os mesmos, quem duplicou as telas
    // foi a pessoa, e não o Windows ao rearrumá-las.
    MonitorSet connected;
};

void WindowsScreen::Work::request(bool withTouch) {
    if (dismissed()) return;
    monitor = VirtualMonitor::open(number);
    if (!monitor) return notify([](const Events& e) { e.closed(Reason::Unsupported); });
    if (withTouch) touch = ScreenTouch::open();
    // A tela só existe a partir da primeira captura, que é quando a mesa descobre o nome dela.
    Desk::Screen screen;
    screen.hold = [this](bool ongoing) { hold(ScreenTouch::Change::Placement, ongoing); };
    screen.arranged = [this](const Arrangement& result) {
        notify([&](const Events& e) { e.arranged(result); });
    };
    screen.dismissed = [this] { return dismissed(); };
    common.desk.join(number, std::move(screen));
    notify([](const Events& e) { e.opened(); });
}

// ---- Captura ----

void WindowsScreen::Work::startCapture(std::uint64_t forEpoch) {
    ScreenStream stream;
    {
        const std::lock_guard lock(mutex);
        stream = wanted;
    }
    {
        const std::lock_guard lock(gate);
        if (!open || epoch != forEpoch) return; // já foi substituída enquanto esperava na fila
    }
    const std::optional<Display> main = mainMonitor();
    common.desk.open(number, stream.display, [&] { return capture(stream, forEpoch); });
    // Arrumar as telas dá ao Windows outra chance de eleger a nova.
    if (main) keepMain(main->name);
}

void WindowsScreen::Work::restartCapture(std::uint64_t forEpoch) {
    {
        const std::lock_guard lock(gate);
        if (!open || epoch != forEpoch) return;
    }
    stopCapture();
    startCapture(forEpoch);
}

std::optional<Display> WindowsScreen::Work::settled(Size pixels, bool mirrorAllowed) {
    const Micros begin = SteadyClock::instance().now();
    // Em um notebook, o Windows duplica a tela que nunca viu. Ela também pode nascer desligada, se foi
    // assim que ficou da última vez.
    int asked = 0;
    while (!dismissed()) {
        const Micros waited = SteadyClock::instance().now() - begin;
        if (waited > kDisplayLimit) break;
        const auto display = displayOf(number);
        const bool mirrored = display && !display->twin.empty();
        // Sem essa escolha, a tela da pessoa nunca vai ao aparelho, nem se o Windows insistir.
        if (mirrored && mirrorAllowed) return display;
        if (display && !mirrored) {
            if (display->pixels == pixels) return display;
            // Trocar o tamanho não cria outra tela, e as janelas da pessoa ficam onde estão. O da
            // repetida não se troca: mudaria também o monitor da pessoa.
            (void)resize(*display, pixels);
        } else if (waited > (asked == 0 ? kExtendAfter : kExtendLimit) && asked < 2) {
            if (mirrored || asked == 1) {
                extendAll();
            } else {
                extendTo(number);
            }
            ++asked;
        }
        std::this_thread::sleep_for(kInterval);
    }
    return std::nullopt;
}

bool WindowsScreen::Work::capture(const ScreenStream& stream, std::uint64_t forEpoch) {
    const auto current = [this, forEpoch] { return open && epoch == forEpoch; };
    const auto fail = [&](Reason reason) {
        const std::lock_guard lock(gate);
        if (current()) events.closed(reason);
        return false;
    };
    const std::optional<Display> main = mainMonitor();
    const MonitorStatus status = monitor->show(stream.display);
    if (status != MonitorStatus::Ok) {
        log::error("tela", "o serviço da tela não a criou (motivo {})", static_cast<int>(status));
        return fail(reasonOf(status));
    }
    const bool chosen = !connected.empty() && connected == connectedMonitors();
    const std::optional<Display> display = settled(stream.display, stream.mirrored || chosen);
    if (!display) {
        log::error("tela", "o Windows não pôs a tela na área de trabalho");
        return fail(Reason::Internal);
    }
    connected = connectedMonitors();
    const bool mirrored = !display->twin.empty();
    {
        const std::lock_guard lock(mutex);
        wanted.mirrored = mirrored;
    }
    {
        const std::lock_guard lock(gate);
        if (!current()) return false;
        events.mirrored(mirrored);
    }
    // Com uma tela a mais, o Windows às vezes elege a nova, e a barra de tarefas iria para o aparelho.
    if (main && !mirrored) keepMain(main->name);
    if (touch) {
        touch->follow(mirrored ? display->twin : display->device,
                      mirrored ? std::optional(stream.display) : std::nullopt);
    }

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
    callbacks.failed = [this, current, forEpoch](Reason reason) {
        if (reason == Reason::Replaced) {
            // Quem para a captura espera por esta thread; por isso a fila é que recomeça.
            if (auto self = weak_from_this().lock()) {
                common.desktop.post(
                    [self = std::move(self), forEpoch] { self->restartCapture(forEpoch); });
            }
            return;
        }
        const std::lock_guard lock(gate);
        if (current()) events.closed(reason);
    };
    callbacks.locate = [owner = number] { return displayOf(owner); };
    const std::lock_guard lock(mutex);
    // Os ajustes de qualidade podem ter mudado enquanto a tela nascia.
    encoder = std::make_unique<ScreenEncoder>(
        *display, *common.codec, H264Encoder::Settings{wanted.video, wanted.fps, wanted.bitrate},
        std::move(callbacks));
    return !mirrored;
}

// ---- Objeto público ----

WindowsScreen::WindowsScreen(ScreenCommon& common, std::int32_t number, bool withTouch,
                             Events events)
    : work_(std::make_shared<Work>(common, number, std::move(events))) {
    common.desktop.post([work = work_, withTouch] { work->request(withTouch); });
}

WindowsScreen::~WindowsScreen() {
    stop();
    {
        const std::lock_guard lock(work_->gate);
        work_->open = false;
    }
    ThreadExecutor& desktop = work_->common.desktop;
    desktop.post([work = std::move(work_)]() mutable { work.reset(); });
}

void WindowsScreen::start(const ScreenStream& stream) {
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
    work_->common.desktop.post([work = work_, epoch] { work->startCapture(epoch); });
}

void WindowsScreen::stop() {
    {
        const std::lock_guard lock(work_->gate);
        ++work_->epoch;
    }
    work_->common.desktop.post([work = work_] { work->stopCapture(); });
}

void WindowsScreen::setVideo(Size video, std::int32_t fps) {
    const std::lock_guard lock(work_->mutex);
    if (work_->wanted.video == video && work_->wanted.fps == fps) return;
    work_->wanted.video = video;
    work_->wanted.fps = fps;
    if (work_->encoder) work_->encoder->setVideo(video, fps);
}

void WindowsScreen::setBitrate(std::uint32_t bps) {
    const std::lock_guard lock(work_->mutex);
    if (work_->wanted.bitrate == bps) return;
    work_->wanted.bitrate = bps;
    if (work_->encoder) work_->encoder->setBitrate(bps);
}

void WindowsScreen::requestKeyframe() {
    const std::lock_guard lock(work_->mutex);
    if (work_->encoder) work_->encoder->forceKeyframe();
}

double WindowsScreen::encodeLoad() const {
    const std::lock_guard lock(work_->mutex);
    return work_->encoder ? work_->encoder->load() : 0.0;
}

TouchInjector* WindowsScreen::touch() {
    return work_->touch.get();
}

void WindowsScreen::arrange(const Placement& placement) {
    work_->common.desktop.post(
        [work = work_, placement] { work->common.desk.arrange(work->number, placement); });
}

std::optional<Placement> WindowsScreen::placement() {
    return work_->common.desk.placement(work_->number);
}

} // namespace md::win
