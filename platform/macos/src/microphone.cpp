// A voz do aparelho em um cabo de áudio virtual. Um microfone próprio exigiria um driver assinado pela
// Apple, e o BlackHole é gratuito e conhecido.
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

#include <AudioToolbox/AudioToolbox.h>
#include <CoreAudio/AudioHardware.h>
#include <unistd.h>

#include "md/core/clock.hpp"
#include "md/core/log.hpp"
#include "md/macos/audio.hpp"
#include "md/macos/cf.hpp"
#include "md/media/opus_codec.hpp"

namespace md {
namespace {

constexpr const char* kCable = "BlackHole";
// De quanto em quanto tempo se olha se alguém ainda grava do cabo.
constexpr Millis kLookInterval{300};

// ---- Perguntas ao CoreAudio ----

AudioObjectPropertyAddress about(AudioObjectPropertySelector property,
                                 AudioObjectPropertyScope scope = kAudioObjectPropertyScopeGlobal) {
    return {property, scope, kAudioObjectPropertyElementMain};
}

std::vector<AudioObjectID> listOf(AudioObjectID owner, const AudioObjectPropertyAddress& address) {
    std::uint32_t size = 0;
    if (AudioObjectGetPropertyDataSize(owner, &address, 0, nullptr, &size) != noErr) return {};
    std::vector<AudioObjectID> found(size / sizeof(AudioObjectID));
    if (found.empty() ||
        AudioObjectGetPropertyData(owner, &address, 0, nullptr, &size, found.data()) != noErr) {
        return {};
    }
    found.resize(size / sizeof(AudioObjectID));
    return found;
}

template <class T>
T valueOf(AudioObjectID object, AudioObjectPropertySelector property) {
    const AudioObjectPropertyAddress address = about(property);
    T value{};
    std::uint32_t size = sizeof value;
    const OSStatus status = AudioObjectGetPropertyData(object, &address, 0, nullptr, &size, &value);
    return status == noErr ? value : T{};
}

std::string textOf(AudioObjectID object, AudioObjectPropertySelector property) {
    const cf::Owned<CFStringRef> text(valueOf<CFStringRef>(object, property));
    return cf::string(text.get());
}

std::vector<AudioObjectID> devices() {
    return listOf(kAudioObjectSystemObject, about(kAudioHardwarePropertyDevices));
}

// O número de um dispositivo muda quando o serviço de som reinicia; o UID, não.
AudioObjectID deviceOf(const std::string& uid) {
    for (const AudioObjectID device : devices()) {
        if (textOf(device, kAudioDevicePropertyDeviceUID) == uid) return device;
    }
    return kAudioObjectUnknown;
}

// Se outro programa está gravando do cabo. Antes do macOS 14 não há como saber, e se supõe que sim.
bool recorded(AudioObjectID cable) {
    const auto programs =
        listOf(kAudioObjectSystemObject, about(kAudioHardwarePropertyProcessObjectList));
    if (programs.empty()) return true;
    return std::ranges::any_of(programs, [cable](AudioObjectID program) {
        if (valueOf<std::uint32_t>(program, kAudioProcessPropertyIsRunningInput) == 0 ||
            valueOf<pid_t>(program, kAudioProcessPropertyPID) == ::getpid()) {
            return false;
        }
        const auto inputs =
            listOf(program, about(kAudioProcessPropertyDevices, kAudioObjectPropertyScopeInput));
        return std::ranges::find(inputs, cable) != inputs.end();
    });
}

// ---- Saída ----

// A saída aberta no cabo. O macOS converte para a taxa em que o cabo estiver.
class CableOutput {
  public:
    // Nulo quando o cabo não aceita som agora.
    [[nodiscard]] static std::unique_ptr<CableOutput> open(AudioObjectID device,
                                                           const CableMicrophone::Source& source);
    ~CableOutput() {
        AudioOutputUnitStop(unit_);
        AudioUnitUninitialize(unit_);
        AudioComponentInstanceDispose(unit_);
    }
    CableOutput(const CableOutput&) = delete;
    CableOutput& operator=(const CableOutput&) = delete;

    [[nodiscard]] AudioObjectID device() const { return device_; }

  private:
    CableOutput(AudioObjectID device, AudioUnit unit, const CableMicrophone::Source& source)
        : device_(device), unit_(unit), source_(source) {}

    static OSStatus render(void* self, AudioUnitRenderActionFlags* flags,
                           const AudioTimeStamp* time, std::uint32_t bus, std::uint32_t frames,
                           AudioBufferList* out);

    const AudioObjectID device_;
    const AudioUnit unit_;
    const CableMicrophone::Source& source_;
};

std::unique_ptr<CableOutput> CableOutput::open(AudioObjectID device,
                                               const CableMicrophone::Source& source) {
    AudioComponentDescription wanted{};
    wanted.componentType = kAudioUnitType_Output;
    wanted.componentSubType = kAudioUnitSubType_HALOutput;
    wanted.componentManufacturer = kAudioUnitManufacturer_Apple;
    AudioComponent component = AudioComponentFindNext(nullptr, &wanted);
    AudioUnit unit = nullptr;
    if (component == nullptr || AudioComponentInstanceNew(component, &unit) != noErr) {
        return nullptr;
    }
    std::unique_ptr<CableOutput> output(new CableOutput(device, unit, source));

    AudioStreamBasicDescription format{};
    format.mSampleRate = kSampleRate;
    format.mFormatID = kAudioFormatLinearPCM;
    format.mFormatFlags = kAudioFormatFlagsNativeFloatPacked;
    format.mFramesPerPacket = 1;
    format.mChannelsPerFrame = 2;
    format.mBitsPerChannel = 32;
    format.mBytesPerFrame = 2 * sizeof(float);
    format.mBytesPerPacket = format.mBytesPerFrame;
    AURenderCallbackStruct callback{};
    callback.inputProc = render;
    callback.inputProcRefCon = output.get();
    const auto set = [unit](AudioUnitPropertyID property, AudioUnitScope scope, const auto& value) {
        return AudioUnitSetProperty(unit, property, scope, 0, &value, sizeof value) == noErr;
    };
    const bool playing =
        set(kAudioOutputUnitProperty_CurrentDevice, kAudioUnitScope_Global, device) &&
        set(kAudioUnitProperty_StreamFormat, kAudioUnitScope_Input, format) &&
        set(kAudioUnitProperty_SetRenderCallback, kAudioUnitScope_Input, callback) &&
        AudioUnitInitialize(unit) == noErr && AudioOutputUnitStart(unit) == noErr;
    if (playing) return output;
    log::debug("som", "o cabo de áudio virtual não abriu");
    return nullptr;
}

OSStatus CableOutput::render(void* self, AudioUnitRenderActionFlags* /*flags*/,
                             const AudioTimeStamp* /*time*/, std::uint32_t /*bus*/,
                             std::uint32_t frames, AudioBufferList* out) {
    auto* samples = static_cast<float*>(out->mBuffers[0].mData);
    static_cast<const CableOutput*>(self)->source_({samples, frames});
    // A voz vem em um canal. De trás para a frente, ela se espalha nos dois sem outra memória.
    for (std::size_t i = frames; i-- > 0;) samples[2 * i] = samples[2 * i + 1] = samples[i];
    return noErr;
}

} // namespace

std::optional<AudioCable> findCable() {
    std::vector<AudioCable> cables;
    for (const AudioObjectID device : devices()) {
        std::string uid = textOf(device, kAudioDevicePropertyDeviceUID);
        if (!uid.starts_with(kCable)) continue;
        cables.push_back({textOf(device, kAudioObjectPropertyName), std::move(uid)});
    }
    if (cables.empty()) return std::nullopt;
    // Há versões de 2, 16 e 64 canais. A de 2, com o nome mais curto, é a que todo programa entende.
    return *std::ranges::min_element(cables, {},
                                     [](const AudioCable& cable) { return cable.uid.size(); });
}

CableMicrophone::CableMicrophone(std::string uid, Source source)
    : uid_(std::move(uid)), source_(std::move(source)), thread_([this] { run(); }) {}

CableMicrophone::~CableMicrophone() {
    {
        const std::lock_guard lock(mutex_);
        stopping_ = true;
    }
    changed_.notify_one();
    thread_.join();
}

void CableMicrophone::setActive(bool active) {
    {
        const std::lock_guard lock(mutex_);
        active_ = active;
    }
    changed_.notify_one();
}

void CableMicrophone::run() {
    std::unique_ptr<CableOutput> output;
    std::unique_lock lock(mutex_);
    while (!stopping_) {
        const bool active = active_;
        lock.unlock();
        const AudioObjectID cable = active ? deviceOf(uid_) : kAudioObjectUnknown;
        const bool wanted = cable != kAudioObjectUnknown && recorded(cable);
        if (output && (!wanted || output->device() != cable)) output.reset();
        if (wanted && !output) output = CableOutput::open(cable, source_);
        lock.lock();
        if (stopping_ || active_ != active) continue;
        if (active) {
            changed_.wait_for(lock, kLookInterval);
        } else {
            changed_.wait(lock);
        }
    }
}

} // namespace md
