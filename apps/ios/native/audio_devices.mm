#import "audio_devices.hpp"

#include <algorithm>
#include <chrono>
#include <span>
#include <utility>

#include "md/core/clock.hpp"
#include "md/core/log.hpp"
#include "md/media/opus_codec.hpp"

namespace md::ios {
namespace {

// Lados da unidade de som, na numeração da Apple.
constexpr AudioUnitElement kSpeaker = 0;
constexpr AudioUnitElement kMicrophone = 1;
// O menor ciclo que o iOS costuma aceitar.
constexpr NSTimeInterval kCycle = 0.005;
// O fim de uma ligação ou a troca de fone deixa o som ocupado por alguns instantes.
constexpr Millis kReopenDelay{120};
constexpr int kMaxAttempts = 5;
// Variação de volume por amostra: de mudo a pleno em 10 ms, sem estalo.
constexpr float kGainStep = 1.0F / 480.0F;

AudioStreamBasicDescription formatOf(UInt32 channels) {
    AudioStreamBasicDescription format{};
    format.mSampleRate = kSampleRate;
    format.mFormatID = kAudioFormatLinearPCM;
    format.mFormatFlags = kAudioFormatFlagIsFloat | kAudioFormatFlagIsPacked;
    format.mFramesPerPacket = 1;
    format.mChannelsPerFrame = channels;
    format.mBitsPerChannel = 8 * sizeof(float);
    format.mBytesPerFrame = channels * static_cast<UInt32>(sizeof(float));
    format.mBytesPerPacket = format.mBytesPerFrame;
    return format;
}

} // namespace

AudioDevices::AudioDevices(AudioReceiver& playback, AudioSender& microphone, Hooks hooks)
    : playback_(playback), microphone_(microphone), hooks_(std::move(hooks)),
      queue_(dispatch_queue_create("br.multidisplay.som",
                                   dispatch_queue_attr_make_with_qos_class(
                                       DISPATCH_QUEUE_SERIAL, QOS_CLASS_USER_INITIATED, 0))) {
    observe(AVAudioSessionInterruptionNotification, ^(NSDictionary* details) {
      NSNumber* const type = details[AVAudioSessionInterruptionTypeKey];
      interruptionChanged(type.unsignedIntegerValue == AVAudioSessionInterruptionTypeBegan);
    });
    observe(AVAudioSessionRouteChangeNotification, ^(NSDictionary*) {
      routeChanged();
    });
    // O serviço de som do sistema recomeçou, e o que foi aberto antes já não vale.
    observe(AVAudioSessionMediaServicesWereResetNotification, ^(NSDictionary*) {
      interrupted_ = false;
      closeUnit();
      refresh();
    });
}

AudioDevices::~AudioDevices() {
    close();
}

void AudioDevices::close() {
    for (const id<NSObject> observer in observers_) {
        [NSNotificationCenter.defaultCenter removeObserver:observer];
    }
    [observers_ removeAllObjects];
    alive_.reset();
    dispatch_sync(queue_, ^{
      wanted_ = {};
      refresh();
    });
}

void AudioDevices::observe(NSNotificationName name, void (^handler)(NSDictionary* details)) {
    const dispatch_queue_t queue = queue_;
    const std::weak_ptr<void> alive = alive_;
    [observers_ addObject:[NSNotificationCenter.defaultCenter
                              addObserverForName:name
                                          object:nil
                                           queue:nil
                                      usingBlock:^(NSNotification* notice) {
                                        NSDictionary* const details = notice.userInfo;
                                        dispatch_async(queue, ^{
                                          if (!alive.expired()) handler(details);
                                        });
                                      }]];
}

void AudioDevices::apply(bool playback, bool microphone) {
    dispatch_async(queue_, ^{
      // O iOS nem sempre avisa que uma interrupção acabou. Quem liga de novo merece uma nova tentativa.
      if ((playback && !wanted_.playback) || (microphone && !wanted_.microphone)) {
          interrupted_ = false;
      }
      wanted_ = {playback, microphone};
      attempts_ = 0;
      refresh();
    });
}

// ---- Fila de som ----

void AudioDevices::refresh() {
    // Durante uma interrupção o sistema já calou a sessão, e recusaria outra.
    const Use wanted = interrupted_ ? Use{} : wanted_;
    if (wanted == open_) return;
    const bool wasOpen = open_.any();
    closeUnit();
    if (!wanted.any()) {
        if (wasOpen && !interrupted_) giveTurnBack();
        return;
    }
    const Reason failure = open(wanted);
    if (failure == Reason::None) {
        open_ = wanted;
        attempts_ = 0;
        return;
    }
    closeUnit();
    if (++attempts_ >= kMaxAttempts) return giveUp(wanted, failure);
    const std::weak_ptr<void> alive = alive_;
    const auto wait = std::chrono::nanoseconds(kReopenDelay).count();
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, wait), queue_, ^{
      if (!alive.expired()) refresh();
    });
}

// Quem tocava antes pode continuar de onde parou.
void AudioDevices::giveTurnBack() {
    [AVAudioSession.sharedInstance setActive:NO
                                 withOptions:AVAudioSessionSetActiveOptionNotifyOthersOnDeactivation
                                       error:nil];
}

void AudioDevices::giveUp(Use use, Reason reason) {
    attempts_ = 0;
    if (use.microphone) {
        // Com os dois ligados, quem costuma impedir é o microfone. O som tenta de novo sem ele.
        wanted_.microphone = false;
        hooks_.microphoneLost(Reason::SensorBusy);
        return refresh();
    }
    wanted_.playback = false;
    giveTurnBack();
    hooks_.playbackLost(reason);
}

Reason AudioDevices::open(Use use) {
    AVAudioSession* const session = AVAudioSession.sharedInstance;
    AVAudioSessionCategory category = AVAudioSessionCategoryPlayback;
    AVAudioSessionCategoryOptions options = 0;
    if (use.microphone) {
        category = AVAudioSessionCategoryPlayAndRecord;
        // Sem elas, o som sairia baixo pelo alto-falante de ligação e não chegaria a um fone sem fio.
        options = AVAudioSessionCategoryOptionDefaultToSpeaker |
                  AVAudioSessionCategoryOptionAllowBluetoothA2DP;
        // Só o microfone não é motivo para calar a música de outro aplicativo.
        if (!use.playback) options |= AVAudioSessionCategoryOptionMixWithOthers;
    }
    NSError* error = nil;
    const BOOL chosen = [session setCategory:category
                                        mode:AVAudioSessionModeDefault
                                     options:options
                                       error:&error];
    [session setPreferredSampleRate:kSampleRate error:nil];
    [session setPreferredIOBufferDuration:kCycle error:nil];
    if (!chosen || ![session setActive:YES error:&error]) {
        log::warn("som", "a sessão de som não abriu ({})", static_cast<long>(error.code));
        return Reason::SensorBusy;
    }
    // O cancelador de eco usa o que está tocando como referência, e por isso os dois passam pela mesma unidade.
    AudioComponentDescription description{};
    description.componentType = kAudioUnitType_Output;
    description.componentSubType = kAudioUnitSubType_RemoteIO;
    if (use.playback && use.microphone) {
        description.componentSubType = kAudioUnitSubType_VoiceProcessingIO;
    }
    description.componentManufacturer = kAudioUnitManufacturer_Apple;
    const AudioComponent component = AudioComponentFindNext(nullptr, &description);
    if (component == nullptr || AudioComponentInstanceNew(component, &unit_) != noErr ||
        !prepare(use)) {
        log::warn("som", "a unidade de som recusou a configuração");
        return Reason::Internal;
    }
    gain_ = 0.0F;
    const OSStatus initialized = AudioUnitInitialize(unit_);
    const OSStatus started = initialized == noErr ? AudioOutputUnitStart(unit_) : initialized;
    if (started != noErr) {
        log::warn("som", "a unidade de som não começou ({})", static_cast<int>(started));
        return Reason::Internal;
    }
    rate_ = session.sampleRate;
    log::info("som", "aberto a {:.0f} Hz, com ciclos de {:.1f} ms", rate_,
              session.IOBufferDuration * 1000.0);
    return Reason::None;
}

template <class T>
bool AudioDevices::set(AudioUnitPropertyID property, AudioUnitScope scope, AudioUnitElement element,
                       const T& value) {
    return AudioUnitSetProperty(unit_, property, scope, element, &value,
                                static_cast<UInt32>(sizeof value)) == noErr;
}

bool AudioDevices::prepare(Use use) {
    const UInt32 speakerOn = use.playback ? 1 : 0;
    const UInt32 microphoneOn = use.microphone ? 1 : 0;
    if (!set(kAudioOutputUnitProperty_EnableIO, kAudioUnitScope_Output, kSpeaker, speakerOn) ||
        !set(kAudioOutputUnitProperty_EnableIO, kAudioUnitScope_Input, kMicrophone, microphoneOn) ||
        !set(kAudioUnitProperty_MaximumFramesPerSlice, kAudioUnitScope_Global, 0, kMaxSlice)) {
        return false;
    }
    if (use.playback) {
        // O cancelador de eco pode aceitar um canal só.
        mono_ = !set(kAudioUnitProperty_StreamFormat, kAudioUnitScope_Input, kSpeaker, formatOf(2));
        if (mono_ &&
            !set(kAudioUnitProperty_StreamFormat, kAudioUnitScope_Input, kSpeaker, formatOf(1))) {
            return false;
        }
        const AURenderCallbackStruct source{&AudioDevices::onRender, this};
        if (!set(kAudioUnitProperty_SetRenderCallback, kAudioUnitScope_Input, kSpeaker, source)) {
            return false;
        }
    }
    if (use.microphone) {
        const AURenderCallbackStruct sink{&AudioDevices::onCapture, this};
        if (!set(kAudioUnitProperty_StreamFormat, kAudioUnitScope_Output, kMicrophone,
                 formatOf(1)) ||
            !set(kAudioOutputUnitProperty_SetInputCallback, kAudioUnitScope_Global, kMicrophone,
                 sink)) {
            return false;
        }
    }
    return true;
}

void AudioDevices::closeUnit() {
    if (open_.playback) {
        const AudioReceiver::Stats stats = playback_.stats();
        log::debug("som", "saída fechada: {} blocos disfarçados, {} atrasados, espera de {:.0f} ms",
                   stats.concealed, stats.late, stats.targetMs);
    }
    open_ = {};
    if (unit_ == nullptr) return;
    AudioOutputUnitStop(unit_);
    AudioUnitUninitialize(unit_);
    AudioComponentInstanceDispose(unit_);
    unit_ = nullptr;
}

// Uma ligação, um alarme ou outro aplicativo assumiu o som.
void AudioDevices::interruptionChanged(bool began) {
    interrupted_ = began;
    // A conversa de uma ligação não pode seguir para o computador assim que ela termina. O som volta sozinho.
    if (began && wanted_.microphone) {
        wanted_.microphone = false;
        hooks_.microphoneLost(Reason::SensorBusy);
    }
    refresh();
}

// A unidade acompanha sozinha a troca de fone. Só uma que parou, ou que passou a outra taxa, precisa reabrir.
void AudioDevices::routeChanged() {
    if (unit_ == nullptr) return;
    UInt32 running = 0;
    UInt32 size = sizeof running;
    const OSStatus known = AudioUnitGetProperty(unit_, kAudioOutputUnitProperty_IsRunning,
                                                kAudioUnitScope_Global, 0, &running, &size);
    if (known == noErr && running != 0 && AVAudioSession.sharedInstance.sampleRate == rate_) return;
    closeUnit();
    refresh();
}

// ---- Tempo real ----

OSStatus AudioDevices::onRender(void* self, AudioUnitRenderActionFlags* /*flags*/,
                                const AudioTimeStamp* /*time*/, UInt32 /*bus*/, UInt32 frames,
                                AudioBufferList* data) {
    static_cast<AudioDevices*>(self)->render(static_cast<float*>(data->mBuffers[0].mData), frames);
    return noErr;
}

void AudioDevices::render(float* out, std::size_t frames) {
    const std::span<float> stereo(mono_ ? mix_.data() : out, frames * 2);
    playback_.pull(stereo, SteadyClock::instance().now());
    const float target = volume_.load(std::memory_order_relaxed);
    for (std::size_t i = 0; i < frames; ++i) {
        gain_ += std::clamp(target - gain_, -kGainStep, kGainStep);
        const float left = stereo[i * 2] * gain_;
        const float right = stereo[i * 2 + 1] * gain_;
        if (mono_) {
            out[i] = (left + right) / 2.0F;
        } else {
            out[i * 2] = left;
            out[i * 2 + 1] = right;
        }
    }
}

OSStatus AudioDevices::onCapture(void* self, AudioUnitRenderActionFlags* flags,
                                 const AudioTimeStamp* time, UInt32 bus, UInt32 frames,
                                 AudioBufferList* /*data*/) {
    auto& devices = *static_cast<AudioDevices*>(self);
    AudioBufferList list{};
    list.mNumberBuffers = 1;
    list.mBuffers[0].mNumberChannels = 1;
    list.mBuffers[0].mDataByteSize = frames * static_cast<UInt32>(sizeof(float));
    list.mBuffers[0].mData = devices.voice_.data();
    const OSStatus status = AudioUnitRender(devices.unit_, flags, time, bus, frames, &list);
    if (status == noErr) devices.microphone_.push({devices.voice_.data(), frames});
    return status;
}

} // namespace md::ios
