#include "md/macos/video.hpp"

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <mutex>
#include <thread>
#include <utility>

#include "capture.hpp"
#include "md/core/log.hpp"
#include "md/core/quality.hpp"

namespace md {
namespace {

constexpr Millis kStep{20};
// De quanto em quanto tempo uma imagem parada pode ser repetida. `StillImage` escolhe quais seguem.
constexpr std::uint64_t kRepeatNs = 16 * NSEC_PER_MSEC;
// Uma tela nova demora um pouco a ser conhecida pelo ScreenCaptureKit.
constexpr Micros kDisplayLimit{5'000'000};
// Folgado: o macOS pode estar esperando a pessoa confirmar a gravação.
constexpr Micros kStartLimit{60'000'000};
constexpr std::int64_t kStopLimitNs = 2 * static_cast<std::int64_t>(NSEC_PER_SEC);
// Imagens que o macOS mantém em rodízio. Aqui ficam a última e as que ainda estão sendo codificadas.
constexpr NSInteger kImages = 6;
constexpr int kMaxPending = 2;
// Quanto o codificador pode ficar sem produzir nada, mesmo refeito, antes de a tela ser encerrada.
constexpr Micros kTroubleLimit{3'000'000};

Micros::rep intervalOf(std::int32_t fps) {
    return 1'000'000 / std::max(fps, 1);
}

// Espera o ScreenCaptureKit responder. Falso quando já não adianta.
bool await(dispatch_semaphore_t answered, const std::function<bool()>& dismissed) {
    const Micros limit = SteadyClock::instance().now() + kStartLimit;
    const auto step = static_cast<std::int64_t>(std::chrono::nanoseconds(kStep).count());
    while (dispatch_semaphore_wait(answered, dispatch_time(DISPATCH_TIME_NOW, step)) != 0) {
        if (dismissed && dismissed()) return false;
        if (SteadyClock::instance().now() > limit) return false;
    }
    return true;
}

SCStreamConfiguration* configurationFor(const H264Encoder::Settings& settings) {
    SCStreamConfiguration* configuration = [[SCStreamConfiguration alloc] init];
    configuration.width = static_cast<std::size_t>(settings.video.width);
    configuration.height = static_cast<std::size_t>(settings.video.height);
    configuration.scalesToFit = YES;
    // Um pixel arredondado no tamanho do vídeo viraria uma borda preta.
    if (@available(macOS 14.0, *)) configuration.preservesAspectRatio = NO;
    // Um décimo a menos do que o intervalo. No limite exato, qualquer oscilação custaria uma imagem, e quem
    // mantém o ritmo é o `FrameLimiter`.
    configuration.minimumFrameInterval = CMTimeMake(9, 10 * std::max(settings.fps, 1));
    configuration.queueDepth = kImages;
    configuration.showsCursor = YES;
    // O protocolo define BT.709, e o codificador recebe a imagem como a placa de vídeo gosta.
    configuration.pixelFormat = kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange;
    configuration.colorMatrix = kCGDisplayStreamYCbCrMatrix_ITU_R_709_2;
    configuration.colorSpaceName = kCGColorSpaceSRGB;
    return configuration;
}

// Com a tela parada, o macOS também manda avisos sem imagem nenhuma.
bool carriesImage(CMSampleBufferRef sample) {
    if (CMSampleBufferGetImageBuffer(sample) == nullptr) return false;
    NSArray* attachments =
        (__bridge NSArray*)CMSampleBufferGetSampleAttachmentsArray(sample, false);
    NSDictionary* details = attachments.firstObject;
    NSNumber* status = details[SCStreamFrameInfoStatus];
    return status.integerValue == SCFrameStatusComplete ||
           status.integerValue == SCFrameStatusStarted;
}

} // namespace

struct ScreenEncoder::Impl {
    Impl(CGDirectDisplayID shown, const VideoCodec& used, const H264Encoder::Settings& settings,
         Events callbacks)
        : display(shown), codec(used), events(std::move(callbacks)), wanted(settings),
          interval(intervalOf(settings.fps)), bitrate(settings.bitrate) {}

    // Só na thread de quem abre e fecha. `weak` vai por valor: os blocos guardariam só a referência.
    [[nodiscard]] Reason open(std::weak_ptr<Impl> weak);
    // Nulo quando a tela não aparece, com o motivo em `reason`.
    [[nodiscard]] SCDisplay* find(Reason& reason) const;
    [[nodiscard]] Reason begin();
    void close();

    // Só na fila da captura.
    void arrived(CMSampleBufferRef sample);
    void offer();
    [[nodiscard]] bool admit(Micros now);
    void encode(Micros now);
    [[nodiscard]] bool prepare(const H264Encoder::Settings& settings);

    // Na thread do codificador.
    void encoded(H264Encoder::Frame&& frame);
    // Qualquer thread.
    void lost(Micros now);
    void fail(Reason reason);
    [[nodiscard]] bool congested();

    const CGDirectDisplayID display;
    const VideoCodec codec;
    const dispatch_queue_t queue = dispatch_queue_create(
        "br.multidisplay.video",
        dispatch_queue_attr_make_with_qos_class(DISPATCH_QUEUE_SERIAL_WITH_AUTORELEASE_POOL,
                                                QOS_CLASS_USER_INTERACTIVE, 0));

    std::mutex audience; // garante que nenhum aviso chegue depois de a captura ser dispensada
    Events events;

    std::mutex mutex;
    H264Encoder::Settings wanted;
    bool keyframe = false; // foi pedido um quadro de referência
    bool again = false;    // o codificador deixou a última imagem de lado
    StillImage still;

    std::atomic<Micros::rep> interval;
    std::atomic<std::uint32_t> bitrate;
    std::atomic<double> load{0.0};
    std::atomic<int> pending{0};            // imagens no codificador
    std::atomic<Micros::rep> troubledAt{0}; // desde quando nada sai dele; zero quando vai bem

    // Só na thread de quem abre e fecha.
    MDCaptureListener* listener = nil;
    SCStream* stream = nil;
    dispatch_source_t timer = nil;

    // Só na fila da captura.
    bool closed = false;
    cf::Owned<CVPixelBufferRef> image; // a última
    std::uint64_t images = 0;
    std::uint64_t admitted = 0;
    FrameLimiter limiter;
    std::unique_ptr<H264Encoder> encoder; // por último: ao sair, ainda entrega o que faltava
};

// ---- Início e fim ----

Reason ScreenEncoder::Impl::open(std::weak_ptr<Impl> weak) {
    Reason reason = Reason::Internal;
    SCDisplay* target = find(reason);
    if (target == nil) return reason;
    listener = [[MDCaptureListener alloc]
        initWithSample:[weak](CMSampleBufferRef sample, SCStreamOutputType /*type*/) {
            if (const auto self = weak.lock()) self->arrived(sample);
        }
        stopped:[weak](NSError* problem) {
            log::warn("vídeo", "o macOS encerrou a captura da tela ({})", problem.code);
            if (const auto self = weak.lock()) self->fail(capture::reasonOf(problem));
        }];
    SCContentFilter* filter = [[SCContentFilter alloc] initWithDisplay:target excludingWindows:@[]];
    SCStream* created = [[SCStream alloc] initWithFilter:filter
                                           configuration:configurationFor(wanted)
                                                delegate:listener];
    NSError* error = nil;
    if (![created addStreamOutput:listener
                             type:SCStreamOutputTypeScreen
               sampleHandlerQueue:queue
                            error:&error]) {
        return capture::reasonOf(error);
    }
    stream = created;
    reason = begin();
    if (reason != Reason::None) return reason;
    timer = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, queue);
    dispatch_source_set_timer(timer, DISPATCH_TIME_NOW, kRepeatNs, kRepeatNs / 8);
    dispatch_source_set_event_handler(timer, ^{
        if (const auto self = weak.lock()) self->offer();
    });
    dispatch_resume(timer);
    return Reason::None;
}

SCDisplay* ScreenEncoder::Impl::find(Reason& reason) const {
    const Micros limit = SteadyClock::instance().now() + kDisplayLimit;
    while (true) {
        __block SCShareableContent* content = nil;
        __block NSError* problem = nil;
        dispatch_semaphore_t answered = dispatch_semaphore_create(0);
        [SCShareableContent
            getShareableContentExcludingDesktopWindows:NO
                                   onScreenWindowsOnly:YES
                                     completionHandler:^(SCShareableContent* found, NSError* failure) {
                                       content = found;
                                       problem = failure;
                                       dispatch_semaphore_signal(answered);
                                     }];
        if (!await(answered, events.dismissed)) return nil;
        if (problem != nil) {
            reason = capture::reasonOf(problem);
            return nil;
        }
        if (SCDisplay* target = capture::displayIn(content, display)) return target;
        if (SteadyClock::instance().now() > limit) return nil;
        std::this_thread::sleep_for(kStep);
    }
}

// Quem desiste de esperar não pode deixar uma captura rodando sem dono.
Reason ScreenEncoder::Impl::begin() {
    const auto abandoned = std::make_shared<std::atomic<bool>>(false);
    SCStream* starting = stream;
    __block NSError* problem = nil;
    dispatch_semaphore_t answered = dispatch_semaphore_create(0);
    [starting startCaptureWithCompletionHandler:^(NSError* failure) {
      problem = failure;
      dispatch_semaphore_signal(answered);
      if (*abandoned) [starting stopCaptureWithCompletionHandler:nil];
    }];
    if (await(answered, events.dismissed)) {
        return problem == nil ? Reason::None : capture::reasonOf(problem);
    }
    // Se a resposta chegar antes desta marca, é o `close()` que para a captura.
    *abandoned = true;
    return Reason::Internal;
}

void ScreenEncoder::Impl::close() {
    {
        const std::lock_guard lock(audience);
        events = {};
    }
    if (timer != nil) dispatch_source_cancel(timer);
    if (stream != nil) {
        dispatch_semaphore_t stopped = dispatch_semaphore_create(0);
        [stream stopCaptureWithCompletionHandler:^(NSError*) {
          dispatch_semaphore_signal(stopped);
        }];
        if (dispatch_semaphore_wait(stopped, dispatch_time(DISPATCH_TIME_NOW, kStopLimitNs)) != 0) {
            log::warn("vídeo", "a captura demora a fechar e vai terminar sozinha");
        }
    }
    dispatch_sync(queue, ^{
      closed = true;
      encoder.reset();
      image.reset();
    });
}

// ---- Imagens ----

void ScreenEncoder::Impl::arrived(CMSampleBufferRef sample) {
    if (closed || !carriesImage(sample)) return;
    image.reset(CVPixelBufferRetain(CMSampleBufferGetImageBuffer(sample)));
    ++images;
    offer();
}

void ScreenEncoder::Impl::offer() {
    if (closed || !image) return;
    const Micros now = SteadyClock::instance().now();
    const Micros since{troubledAt};
    if (since != Micros{0} && now - since > kTroubleLimit) {
        log::error("vídeo", "o codificador parou de responder");
        closed = true;
        return fail(Reason::Internal);
    }
    if (admit(now)) encode(now);
}

// Imagem nova, ou parada que ainda ganha nitidez, e só se houver vaga: pular aqui custa menos do que
// codificar um quadro que ficaria na fila.
bool ScreenEncoder::Impl::admit(Micros now) {
    const Micros spacing{interval};
    const std::lock_guard lock(mutex);
    const bool fresh = images != admitted || again;
    if (!fresh && !still.repeatDue(now)) return false;
    if (pending >= kMaxPending || !limiter.ready(now, spacing) || congested()) return false;
    limiter.take(now, spacing);
    if (fresh) {
        still.changed(now);
    } else {
        still.repeated(now);
    }
    admitted = images;
    again = false;
    return true;
}

void ScreenEncoder::Impl::encode(Micros now) {
    H264Encoder::Settings settings;
    bool asked = false;
    {
        const std::lock_guard lock(mutex);
        settings = wanted;
        asked = std::exchange(keyframe, false);
    }
    if (prepare(settings)) {
        ++pending;
        if (encoder->encode(image.get(), now, asked)) return;
    }
    // O próximo começa por um quadro de referência, como todo codificador novo.
    encoder.reset();
    pending = 0;
    lost(now);
}

bool ScreenEncoder::Impl::prepare(const H264Encoder::Settings& settings) {
    if (encoder && encoder->settings().video == settings.video) {
        const H264Encoder::Settings& current = encoder->settings();
        if (current.bitrate != settings.bitrate || current.fps != settings.fps) {
            encoder->setRate(settings.bitrate, settings.fps);
        }
        return true;
    }
    // O antigo sai antes, e com ele os quadros que ainda não entregou.
    encoder.reset();
    pending = 0;
    encoder = H264Encoder::open(codec, settings, [this](H264Encoder::Frame&& frame) {
        encoded(std::move(frame));
    });
    return encoder != nullptr;
}

// ---- Quadros prontos ----

void ScreenEncoder::Impl::encoded(H264Encoder::Frame&& frame) {
    const Micros now = SteadyClock::instance().now();
    --pending;
    if (frame.annexB.empty()) {
        if (frame.keyframe) {
            const std::lock_guard lock(mutex);
            keyframe = true;
        }
        return lost(now);
    }
    troubledAt = 0;
    const Micros::rep spacing = interval;
    const auto spent = static_cast<double>((now - frame.captured).count());
    load = load * 0.9 + 0.1 * spent / static_cast<double>(spacing);
    const std::size_t share = bitrate / 8 * static_cast<std::uint64_t>(spacing) / 1'000'000;
    {
        const std::lock_guard lock(mutex);
        still.encoded(now, frame.annexB.size(), share);
    }
    const std::lock_guard lock(audience);
    if (events.frame) events.frame(std::move(frame.annexB), frame.captured, frame.keyframe);
}

void ScreenEncoder::Impl::lost(Micros now) {
    Micros::rep well = 0;
    troubledAt.compare_exchange_strong(well, now.count());
    const std::lock_guard lock(mutex);
    again = true;
}

void ScreenEncoder::Impl::fail(Reason reason) {
    const std::lock_guard lock(audience);
    if (events.failed) std::exchange(events.failed, nullptr)(reason);
}

bool ScreenEncoder::Impl::congested() {
    const std::lock_guard lock(audience);
    return !events.congested || events.congested();
}

// ---- Objeto público ----

ScreenEncoder::ScreenEncoder(std::shared_ptr<Impl> impl) : impl_(std::move(impl)) {}

std::unique_ptr<ScreenEncoder> ScreenEncoder::start(CGDirectDisplayID display,
                                                    const VideoCodec& codec,
                                                    const H264Encoder::Settings& settings,
                                                    Events events) {
    @autoreleasepool {
        std::unique_ptr<ScreenEncoder> encoder(
            new ScreenEncoder(std::make_shared<Impl>(display, codec, settings, std::move(events))));
        Impl& self = *encoder->impl_;
        const Reason reason = self.open(encoder->impl_);
        if (reason == Reason::None) return encoder;
        log::error("vídeo", "a captura da tela não começou ({})", toString(reason));
        self.fail(reason);
        return nullptr;
    }
}

ScreenEncoder::~ScreenEncoder() {
    @autoreleasepool {
        impl_->close();
    }
}

void ScreenEncoder::setBitrate(std::uint32_t bps) {
    impl_->bitrate = bps;
    const std::lock_guard lock(impl_->mutex);
    impl_->wanted.bitrate = bps;
}

void ScreenEncoder::setVideo(Size video, std::int32_t fps) {
    Impl& self = *impl_;
    self.interval = intervalOf(fps);
    H264Encoder::Settings settings;
    {
        const std::lock_guard lock(self.mutex);
        self.wanted.video = video;
        self.wanted.fps = fps;
        self.still.hurry();
        settings = self.wanted;
    }
    // Até a primeira imagem no tamanho novo, o codificador estica a que já tem.
    @autoreleasepool {
        [self.stream updateConfiguration:configurationFor(settings) completionHandler:nil];
    }
}

void ScreenEncoder::forceKeyframe() {
    const std::lock_guard lock(impl_->mutex);
    impl_->keyframe = true;
    impl_->still.hurry();
}

void ScreenEncoder::refresh() {
    const std::weak_ptr<Impl> weak = impl_;
    @autoreleasepool {
        [SCShareableContent
            getShareableContentExcludingDesktopWindows:NO
                                   onScreenWindowsOnly:YES
                                     completionHandler:^(SCShareableContent* content, NSError*) {
                                       const auto self = weak.lock();
                                       if (!self) return;
                                       SCDisplay* target =
                                           capture::displayIn(content, self->display);
                                       if (target == nil) return;
                                       SCContentFilter* filter =
                                           [[SCContentFilter alloc] initWithDisplay:target
                                                                   excludingWindows:@[]];
                                       [self->stream updateContentFilter:filter
                                                       completionHandler:nil];
                                     }];
    }
}

double ScreenEncoder::load() const {
    return impl_->load;
}

} // namespace md
