// Junta a tela virtual, a captura e o toque. O que demora corre na fila da área de trabalho, e não no
// motor.
#include "screen.hpp"

#include <mutex>

#include <ApplicationServices/ApplicationServices.h>

#include "md/core/log.hpp"
#include "md/macos/cf.hpp"
#include "md/macos/displays.hpp"
#include "md/macos/mouse_touch.hpp"
#include "md/macos/video.hpp"
#include "md/macos/virtual_display.hpp"
#include "screen_access.hpp"

namespace md {
namespace {

// De quanto em quanto tempo se olha se a pessoa já respondeu.
constexpr Micros kAnswerInterval{50'000};
// Quando a pessoa liga o toque em uma tela aberta sem ele, a sessão a refaz na mesma hora. É só então que
// vale interrompê-la com a janela do sistema.
constexpr Micros kSameMoment{250'000};

bool touchAllowed(bool ask) {
    const auto options =
        cf::dictionary({{kAXTrustedCheckOptionPrompt, ask ? kCFBooleanTrue : kCFBooleanFalse}});
    return AXIsProcessTrustedWithOptions(options.get());
}

} // namespace

// Compartilhado com as tarefas ainda na fila, que podem terminar depois do objeto público.
struct MacScreen::Work : std::enable_shared_from_this<Work> {
    using Answer = std::shared_ptr<const std::atomic<ScreenAccess>>;

    Work(ScreenCommon& shared, std::int32_t device, Events callbacks)
        : common(shared), number(device), events(std::move(callbacks)) {}
    ~Work() {
        common.desk.leave(number, [this] {
            stopCapture();
            touch.reset();
            dropDisplay();
        });
    }

    void hold(MouseTouch::Change change, bool ongoing) const {
        if (touch) touch->hold(change, ongoing);
    }
    [[nodiscard]] bool dismissed() {
        const std::lock_guard lock(gate);
        return !open;
    }

    // Daqui até a captura, só na fila da área de trabalho.
    void expect(const Answer& answer, bool withTouch);
    void allowed(bool withTouch);
    void startCapture(std::uint64_t forEpoch);
    [[nodiscard]] bool capture(const ScreenStream& stream, std::uint64_t forEpoch);
    // Deixa a tela com o tamanho pedido, sem refazê-la sempre que der: as janelas ficam onde estão.
    [[nodiscard]] bool fit(Size pixels);
    void dropDisplay();
    void stopCapture() {
        hold(MouseTouch::Change::Picture, true);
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
    std::atomic<CGDirectDisplayID> shown{kCGNullDirectDisplay}; // a tela em que os dedos caem
    std::unique_ptr<MouseTouch> touch;

    // Só na fila da área de trabalho.
    double scale = 1.0; // a que a tela terá ao nascer
    std::unique_ptr<VirtualDisplay> display;
};

// ---- Permissão ----

void MacScreen::Work::expect(const Answer& answer, bool withTouch) {
    const auto closed = [this](Reason reason) {
        notify([&](const Events& e) { e.closed(reason); });
    };
    switch (answer->load()) {
    case ScreenAccess::Asked:
        common.desktop.postAfter(kAnswerInterval, [weak = weak_from_this(), answer, withTouch] {
            if (const auto work = weak.lock()) work->expect(answer, withTouch);
        });
        return;
    case ScreenAccess::Granted: return allowed(withTouch);
    case ScreenAccess::Refused: return closed(Reason::PermissionDenied);
    case ScreenAccess::Failed: return closed(Reason::Internal);
    }
}

void MacScreen::Work::allowed(bool withTouch) {
    if (withTouch && touchAllowed(false)) {
        auto injector = std::make_unique<MouseTouch>([this] {
            const CGDirectDisplayID id = shown;
            // Pedir a lista é o que atualiza o lugar das telas em um processo sem janelas.
            (void)displays::online();
            return id == kCGNullDirectDisplay ? RectF{} : displays::areaOf(id);
        });
        const std::lock_guard lock(gate);
        touch = std::move(injector);
    }
    // A tela só existe a partir da primeira captura, que é quando a mesa descobre o nome dela.
    Desk::Screen screen;
    screen.hold = [this](bool ongoing) { hold(MouseTouch::Change::Placement, ongoing); };
    screen.arranged = [this](const Arrangement& result) {
        notify([&](const Events& e) { e.arranged(result); });
    };
    screen.dismissed = [this] { return dismissed(); };
    common.desk.join(number, std::move(screen));
    notify([](const Events& e) { e.opened(); });
}

// ---- Captura ----

void MacScreen::Work::startCapture(std::uint64_t forEpoch) {
    ScreenStream stream;
    {
        const std::lock_guard lock(mutex);
        stream = wanted;
    }
    {
        const std::lock_guard lock(gate);
        if (!open || epoch != forEpoch) return; // já foi substituída enquanto esperava na fila
    }
    common.desk.open(number, stream.display, [&] { return capture(stream, forEpoch); });
}

void MacScreen::Work::dropDisplay() {
    if (!display) return;
    shown = kCGNullDirectDisplay;
    common.board.remove(*display);
    display.reset();
}

bool MacScreen::Work::fit(Size pixels) {
    if (display) {
        const VirtualDisplay::Shape shape = display->shape();
        if (shape.pixels == pixels || display->reshape(pixels, shape.scale)) return true;
        log::info("tela", "a tela não comporta o tamanho novo e será refeita");
        dropDisplay();
    }
    display = VirtualDisplay::create(number, pixels, scale);
    if (!display) return false;
    shown = display->id();
    common.board.add(*display, [this] {
        if (encoder) encoder->refresh();
    });
    return true;
}

// Verdadeiro quando a tela ficou com o tamanho pedido, que é o que a mesa precisa saber.
bool MacScreen::Work::capture(const ScreenStream& stream, std::uint64_t forEpoch) {
    const auto current = [this, forEpoch] { return open && epoch == forEpoch; };
    // Uma tela que já existia só morre se o processo dela cair, e então a sessão começa outra.
    if ((display && !display->alive()) || !fit(stream.display)) {
        log::error("tela", "o macOS não manteve a tela virtual");
        const std::lock_guard lock(gate);
        if (current()) events.closed(Reason::Internal);
        return false;
    }
    ScreenEncoder::Events callbacks;
    callbacks.frame = [this, current, first = true](Bytes&& data, Micros captured,
                                                    bool keyframe) mutable {
        const std::lock_guard lock(gate);
        if (!current()) return;
        if (std::exchange(first, false)) hold(MouseTouch::Change::Picture, false);
        events.frame(std::move(data), captured, keyframe);
    };
    callbacks.congested = [this, current] {
        const std::lock_guard lock(gate);
        return !current() || events.congested();
    };
    callbacks.failed = [this, current](Reason reason) {
        const std::lock_guard lock(gate);
        if (current()) events.closed(reason);
    };
    callbacks.dismissed = [this, current] {
        const std::lock_guard lock(gate);
        return !current();
    };
    auto opened =
        ScreenEncoder::start(display->id(), *common.codec,
                             {stream.video, stream.fps, stream.bitrate}, std::move(callbacks));
    if (!opened) return true;
    const std::lock_guard lock(mutex);
    // Ajustes de qualidade pedidos enquanto a captura abria.
    if (wanted.video != stream.video || wanted.fps != stream.fps) {
        opened->setVideo(wanted.video, wanted.fps);
    }
    if (wanted.bitrate != stream.bitrate) opened->setBitrate(wanted.bitrate);
    encoder = std::move(opened);
    return true;
}

// ---- Objeto público ----

MacScreen::MacScreen(ScreenCommon& common, std::int32_t number, bool withTouch, Touchless touchless,
                     Events events)
    : touchless_(std::move(touchless)),
      work_(std::make_shared<Work>(common, number, std::move(events))) {
    const Micros left{touchless_->load()};
    const bool insist = left != Micros{0} && SteadyClock::instance().now() - left < kSameMoment;
    common.desktop.post([work = work_, withTouch, insist] {
        if (work->dismissed()) return;
        if (withTouch && insist) (void)touchAllowed(true);
        work->expect(askScreenAccess(), withTouch);
    });
}

MacScreen::~MacScreen() {
    stop();
    {
        const std::lock_guard lock(work_->gate);
        work_->open = false;
        *touchless_ = work_->touch ? 0 : SteadyClock::instance().now().count();
    }
    ThreadExecutor& desktop = work_->common.desktop;
    desktop.post([work = std::move(work_)]() mutable { work.reset(); });
}

void MacScreen::start(const ScreenStream& stream) {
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

void MacScreen::stop() {
    {
        const std::lock_guard lock(work_->gate);
        ++work_->epoch;
    }
    work_->common.desktop.post([work = work_] { work->stopCapture(); });
}

void MacScreen::setVideo(Size video, std::int32_t fps) {
    const std::lock_guard lock(work_->mutex);
    if (work_->wanted.video == video && work_->wanted.fps == fps) return;
    work_->wanted.video = video;
    work_->wanted.fps = fps;
    if (work_->encoder) work_->encoder->setVideo(video, fps);
}

void MacScreen::setBitrate(std::uint32_t bps) {
    const std::lock_guard lock(work_->mutex);
    if (work_->wanted.bitrate == bps) return;
    work_->wanted.bitrate = bps;
    if (work_->encoder) work_->encoder->setBitrate(bps);
}

void MacScreen::requestKeyframe() {
    const std::lock_guard lock(work_->mutex);
    if (work_->encoder) work_->encoder->forceKeyframe();
}

double MacScreen::encodeLoad() const {
    const std::lock_guard lock(work_->mutex);
    return work_->encoder ? work_->encoder->load() : 0.0;
}

TouchInjector* MacScreen::touch() {
    return work_->touch.get();
}

void MacScreen::arrange(const Placement& placement) {
    work_->common.desktop.post([work = work_, placement] {
        work->scale = placement.scale;
        work->common.desk.arrange(work->number, placement);
    });
}

std::optional<Placement> MacScreen::placement() {
    return work_->common.desk.placement(work_->number);
}

} // namespace md
