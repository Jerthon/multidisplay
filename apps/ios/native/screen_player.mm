#import "screen_player.hpp"

#include <utility>

#include "avcc.hpp"
#include "md/core/log.hpp"
#include "md/media/h264.hpp"

namespace md::ios {
namespace {

// 100 ms a 60 quadros por segundo. Atraso maior não se recupera: é melhor recomeçar.
constexpr std::size_t kMaxQueued = 6;
// A camada avisa quando acumula quadros. Uma fila que não esvazia em alguns segundos é um atraso que só sai
// com um recomeço.
constexpr int kMaxBehind = 120;
constexpr Micros kRequestInterval{300'000};
// Quem falha tantas vezes, sem este intervalo de acerto entre elas, não vai conseguir.
constexpr int kMaxFailures = 5;
constexpr Micros kFailureWindow{5'000'000};

Micros now() {
    return SteadyClock::instance().now();
}

// Os dois caminhos não podem se misturar: a partir do iOS 17 tudo passa pelo objeto da camada, e antes dele a
// própria camada faz esse papel.
bool broken(id<AVQueuedSampleBufferRendering> output) {
    if (@available(iOS 17.0, *)) {
        AVSampleBufferVideoRenderer* const renderer = (AVSampleBufferVideoRenderer*)output;
        return renderer.status == AVQueuedSampleBufferRenderingStatusFailed ||
               renderer.requiresFlushToResumeDecoding;
    }
    AVSampleBufferDisplayLayer* const layer = (AVSampleBufferDisplayLayer*)output;
    return layer.status == AVQueuedSampleBufferRenderingStatusFailed ||
           layer.requiresFlushToResumeDecoding;
}

void flushWithImage(id<AVQueuedSampleBufferRendering> output, void (^done)()) {
    if (@available(iOS 17.0, *)) {
        [(AVSampleBufferVideoRenderer*)output flushWithRemovalOfDisplayedImage:YES
                                                             completionHandler:done];
    } else {
        [(AVSampleBufferDisplayLayer*)output flushAndRemoveImage];
        done();
    }
}

CfRef<CMVideoFormatDescriptionRef> formatOf(const std::vector<Bytes>& parameters) {
    std::vector<const std::uint8_t*> pointers;
    std::vector<std::size_t> sizes;
    for (const Bytes& set : parameters) {
        pointers.push_back(set.data());
        sizes.push_back(set.size());
    }
    CMVideoFormatDescriptionRef format = nullptr;
    const OSStatus status = CMVideoFormatDescriptionCreateFromH264ParameterSets(
        kCFAllocatorDefault, parameters.size(), pointers.data(), sizes.data(), 4, &format);
    if (status != noErr) return nullptr;
    return CfRef<CMVideoFormatDescriptionRef>(format);
}

CfRef<CMSampleBufferRef> sampleOf(const Bytes& units, CMVideoFormatDescriptionRef format,
                                  bool keyframe) {
    const std::size_t size = units.size();
    CMBlockBufferRef memory = nullptr;
    if (CMBlockBufferCreateWithMemoryBlock(kCFAllocatorDefault, nullptr, size, kCFAllocatorDefault,
                                           nullptr, 0, size, kCMBlockBufferAssureMemoryNowFlag,
                                           &memory) != kCMBlockBufferNoErr) {
        return nullptr;
    }
    const CfRef<CMBlockBufferRef> block(memory);
    if (CMBlockBufferReplaceDataBytes(units.data(), memory, 0, size) != kCMBlockBufferNoErr) {
        return nullptr;
    }
    // A hora não decide nada, porque cada quadro aparece assim que fica pronto; ela só não pode se repetir.
    CMSampleTimingInfo timing{};
    timing.duration = kCMTimeInvalid;
    timing.presentationTimeStamp = CMClockGetTime(CMClockGetHostTimeClock());
    timing.decodeTimeStamp = kCMTimeInvalid;
    CMSampleBufferRef created = nullptr;
    if (CMSampleBufferCreateReady(kCFAllocatorDefault, memory, format, 1, 1, &timing, 1, &size,
                                  &created) != noErr) {
        return nullptr;
    }
    CfRef<CMSampleBufferRef> sample(created);
    const CFArrayRef all = CMSampleBufferGetSampleAttachmentsArray(created, true);
    const auto attachments =
        static_cast<CFMutableDictionaryRef>(const_cast<void*>(CFArrayGetValueAtIndex(all, 0)));
    const CFBooleanRef dependent = keyframe ? kCFBooleanFalse : kCFBooleanTrue;
    CFDictionarySetValue(attachments, kCMSampleAttachmentKey_DisplayImmediately, kCFBooleanTrue);
    CFDictionarySetValue(attachments, kCMSampleAttachmentKey_NotSync, dependent);
    CFDictionarySetValue(attachments, kCMSampleAttachmentKey_DependsOnOthers, dependent);
    return sample;
}

} // namespace

ScreenPlayer::ScreenPlayer(Hooks hooks)
    : hooks_(std::move(hooks)),
      queue_(dispatch_queue_create(
          "br.multidisplay.tela",
          dispatch_queue_attr_make_with_qos_class(DISPATCH_QUEUE_SERIAL_WITH_AUTORELEASE_POOL,
                                                  QOS_CLASS_USER_INTERACTIVE, 0))) {}

ScreenPlayer::~ScreenPlayer() {
    close();
}

void ScreenPlayer::close() {
    setLayer(nil);
    alive_.reset();
    dispatch_sync(queue_, ^{
    });
}

void ScreenPlayer::setLayer(AVSampleBufferDisplayLayer* layer) {
    NSNotificationCenter* const center = NSNotificationCenter.defaultCenter;
    if (failureObserver_ != nil) [center removeObserver:failureObserver_];
    failureObserver_ = nil;

    Output output = nil;
    if (layer != nil) {
        NSNotificationName failure = nil;
        if (@available(iOS 17.0, *)) {
            output = layer.sampleBufferRenderer;
            failure = AVSampleBufferVideoRendererDidFailToDecodeNotification;
        } else {
            output = layer;
            failure = AVSampleBufferDisplayLayerFailedToDecodeNotification;
        }
        const dispatch_queue_t queue = queue_;
        const std::weak_ptr<void> alive = alive_;
        // Com a tela do computador parada, nenhum outro quadro viria revelar a falha.
        failureObserver_ = [center addObserverForName:failure
                                               object:output
                                                queue:nil
                                           usingBlock:^(NSNotification*) {
                                             dispatch_async(queue, ^{
                                               if (!alive.expired()) failed(output);
                                             });
                                           }];
    }

    Output previous = nil;
    bool expecting = false;
    {
        const std::lock_guard lock(mutex_);
        previous = std::exchange(output_, output);
        clearing_ = 0; // a limpeza em andamento era da camada anterior
        restart();
        expecting = output_ != nil && active_;
    }
    if (previous != nil) removeImage(previous);
    hide();
    if (expecting) requestKeyframe();
}

void ScreenPlayer::restart() {
    frames_.clear();
    waitingKeyframe_ = true;
    ++round_;
}

// A limpeza termina depois, por conta do sistema, e levaria junto o quadro completo que chegasse antes do
// fim. Os seguintes dependem dele, e a tela ficaria preta. Por isso os quadros esperam por ela.
void ScreenPlayer::removeImage(Output output) {
    std::uint64_t turn = 0;
    {
        const std::lock_guard lock(mutex_);
        turn = ++clearings_;
        if (output == output_) clearing_ = turn;
    }
    const dispatch_queue_t queue = queue_;
    const std::weak_ptr<void> alive = alive_;
    dispatch_async(queue_, ^{
      flushWithImage(output, ^{
        dispatch_async(queue, ^{
          if (!alive.expired()) cleared(turn);
        });
      });
    });
}

void ScreenPlayer::configure(const msg::ScreenConfig& config) {
    Output reshaped = nil;
    {
        const std::lock_guard lock(mutex_);
        if (display_ != config.display) reshaped = output_;
        display_ = config.display;
        active_ = true;
        failures_ = 0;
        restart();
    }
    // Quando muda só a qualidade, a última imagem continua até a próxima chegar.
    if (reshaped == nil) return;
    removeImage(reshaped);
    hide();
}

void ScreenPlayer::stop() {
    Output output = nil;
    {
        const std::lock_guard lock(mutex_);
        output = output_;
        active_ = false;
        display_ = {};
        restart();
    }
    if (output != nil) removeImage(output);
    hide();
}

void ScreenPlayer::push(Message&& frame) {
    bool lost = false;
    {
        const std::lock_guard lock(mutex_);
        if (!active_ || output_ == nil) return;
        if (frame.keyframe && h264::startsSequence(frame.payload)) {
            // Um quadro completo dispensa tudo o que ainda não foi mostrado.
            frames_.clear();
            waitingKeyframe_ = false;
        } else if (frames_.size() >= kMaxQueued) {
            frames_.clear();
            waitingKeyframe_ = true;
            stale_ = true;
        }
        lost = waitingKeyframe_;
        if (!lost) frames_.push_back(std::move(frame));
    }
    if (lost) {
        requestKeyframe();
    } else {
        dispatch_async(queue_, ^{
          showNext();
        });
    }
}

void ScreenPlayer::requestKeyframe() {
    Micros::rep last = lastRequest_;
    const Micros::rep current = now().count();
    if (current - last < kRequestInterval.count()) return;
    if (lastRequest_.compare_exchange_strong(last, current)) hooks_.keyframeNeeded();
}

void ScreenPlayer::announce(Picture picture) {
    if (std::exchange(picture_, picture) != picture) hooks_.picture(picture);
}

void ScreenPlayer::hide(Picture picture) {
    const std::lock_guard lock(pictureMutex_);
    announce(picture);
}

void ScreenPlayer::reveal(std::uint64_t round) {
    const std::lock_guard lock(pictureMutex_);
    {
        // Um quadro antigo, entregue enquanto a tela era desligada, não pode reaparecer.
        const std::lock_guard state(mutex_);
        if (!active_ || round_ != round) return;
    }
    announce(Picture::Visible);
}

// ---- Fila de exibição ----

void ScreenPlayer::cleared(std::uint64_t turn) {
    std::size_t waiting = 0;
    {
        const std::lock_guard lock(mutex_);
        if (clearing_ != turn) return; // outra limpeza começou depois desta
        clearing_ = 0;
        waiting = frames_.size();
    }
    for (; waiting > 0; --waiting) showNext();
}

void ScreenPlayer::showNext() {
    Message frame;
    Output output = nil;
    std::uint64_t round = 0;
    bool stale = false;
    {
        const std::lock_guard lock(mutex_);
        if (frames_.empty() || clearing_ != 0) return;
        frame = std::move(frames_.front());
        frames_.pop_front();
        output = output_;
        round = round_;
        stale = std::exchange(stale_, false);
    }
    if (frame.keyframe) {
        // Nem todo codificador do PC grava o padrão de cor nem promete quadros em ordem.
        h264::completeParameters(frame.payload);
        if (!describe(frame)) return failed(output);
    }
    if (broken(output)) {
        // O sistema toma o decodificador de quem sai da frente. Só um quadro completo o devolve.
        if (!frame.keyframe) return failed(output);
        stale = true;
    }
    if (stale) [output flush];
    const Bytes units = toAvcc(frame.payload);
    if (units.empty()) return;
    const CfRef<CMSampleBufferRef> sample = sampleOf(units, format_.get(), frame.keyframe);
    if (!sample) return failed(output);
    [output enqueueSampleBuffer:sample.get()];
    if (broken(output)) return failed(output);
    behind_ = output.readyForMoreMediaData ? 0 : behind_ + 1;
    if (behind_ >= kMaxBehind) return recover(output);
    hooks_.presented(frame.captureUs, now());
    reveal(round);
}

bool ScreenPlayer::describe(const Message& keyframe) {
    std::vector<Bytes> parameters = parameterSets(keyframe.payload);
    // Só o primeiro quadro de uma sequência é obrigado a trazê-los.
    if (!parameters.empty() && parameters != parameters_) {
        format_ = formatOf(parameters);
        parameters_ = std::move(parameters);
    }
    return format_ != nullptr;
}

void ScreenPlayer::failed(Output output) {
    bool hopeless = false;
    {
        const std::lock_guard lock(mutex_);
        // A mesma falha pode ser notada ao entregar o quadro e chegar de novo pelo aviso do sistema.
        if (!active_ || waitingKeyframe_ || output_ != output) return;
        const Micros current = now();
        failures_ = current - lastFailure_ < kFailureWindow ? failures_ + 1 : 1;
        lastFailure_ = current;
        hopeless = failures_ >= kMaxFailures;
        if (hopeless) {
            active_ = false;
            restart();
        }
    }
    if (!hopeless) {
        log::warn("tela", "a decodificação falhou; recomeçando");
        return recover(output);
    }
    log::error("tela", "o aparelho não conseguiu decodificar a imagem");
    flushWithImage(output, ^{
    });
    hide(Picture::Failed);
}

void ScreenPlayer::recover(Output output) {
    {
        const std::lock_guard lock(mutex_);
        restart();
    }
    [output flush];
    behind_ = 0;
    // O pedido anterior pode ser recente demais para repetir agora, e a tela do computador pode estar parada.
    const std::weak_ptr<void> alive = alive_;
    const auto wait = std::chrono::nanoseconds(kRequestInterval).count();
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, wait), queue_, ^{
      if (!alive.expired()) requestIfWaiting();
    });
}

void ScreenPlayer::requestIfWaiting() {
    {
        const std::lock_guard lock(mutex_);
        if (!active_ || output_ == nil || !waitingKeyframe_) return;
    }
    requestKeyframe();
}

} // namespace md::ios
