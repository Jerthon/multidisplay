// Dispositivos de som pela AAudio, a partir do Android 9.
#include <cstdint>
#include <memory>
#include <span>

#include <aaudio/AAudio.h>

#include "audio_devices.hpp"
#include "md/core/log.hpp"
#include "md/media/opus_codec.hpp"

namespace md::android {
namespace {

struct BuilderDelete {
    void operator()(AAudioStreamBuilder* builder) const { AAudioStreamBuilder_delete(builder); }
};
using BuilderRef = std::unique_ptr<AAudioStreamBuilder, BuilderDelete>;

BuilderRef newBuilder(aaudio_direction_t direction, std::int32_t channels) {
    AAudioStreamBuilder* raw = nullptr;
    if (AAudio_createStreamBuilder(&raw) != AAUDIO_OK) return nullptr;
    AAudioStreamBuilder_setDirection(raw, direction);
    AAudioStreamBuilder_setPerformanceMode(raw, AAUDIO_PERFORMANCE_MODE_LOW_LATENCY);
    AAudioStreamBuilder_setSampleRate(raw, kSampleRate);
    AAudioStreamBuilder_setChannelCount(raw, channels);
    AAudioStreamBuilder_setFormat(raw, AAUDIO_FORMAT_PCM_FLOAT);
    return BuilderRef(raw);
}

} // namespace

struct AudioDevices::AAudioDevice final : Device {
    explicit AAudioDevice(AudioDevices& devices) : owner(devices) {}
    ~AAudioDevice() override {
        if (stream == nullptr) return;
        AAudioStream_requestStop(stream);
        AAudioStream_close(stream);
    }

    [[nodiscard]] bool open(AAudioStreamBuilder* builder, const char* what) {
        const aaudio_result_t opened = AAudioStreamBuilder_openStream(builder, &stream);
        if (opened == AAUDIO_OK) return true;
        log::warn("som", "falha ao abrir {}: {}", what, AAudio_convertResultToText(opened));
        return false;
    }

    static aaudio_data_callback_result_t onPlay(AAudioStream* stream, void* self, void* data,
                                                std::int32_t frames) {
        auto& device = *static_cast<AAudioDevice*>(self);
        device.owner.render({static_cast<float*>(data), static_cast<std::size_t>(frames) * 2});
        // Cada falha do hardware acrescenta um ciclo de folga, até a capacidade do dispositivo.
        const std::int32_t underruns = AAudioStream_getXRunCount(stream);
        if (underruns > device.underruns) {
            device.underruns = underruns;
            AAudioStream_setBufferSizeInFrames(stream, AAudioStream_getBufferSizeInFrames(stream) +
                                                           AAudioStream_getFramesPerBurst(stream));
        }
        return AAUDIO_CALLBACK_RESULT_CONTINUE;
    }
    static aaudio_data_callback_result_t onRecord(AAudioStream* /*stream*/, void* self, void* data,
                                                  std::int32_t frames) {
        static_cast<AAudioDevice*>(self)->owner.capture(
            {static_cast<const float*>(data), static_cast<std::size_t>(frames)});
        return AAUDIO_CALLBACK_RESULT_CONTINUE;
    }
    static void onSpeakerError(AAudioStream* /*stream*/, void* self, aaudio_result_t /*error*/) {
        static_cast<AAudioDevice*>(self)->owner.speakerLost();
    }
    static void onMicrophoneError(AAudioStream* /*stream*/, void* self, aaudio_result_t /*error*/) {
        static_cast<AAudioDevice*>(self)->owner.microphoneLost();
    }

    AudioDevices& owner;
    AAudioStream* stream = nullptr;
    std::int32_t underruns = 0; // só a thread de reprodução
};

AudioDevices::DeviceRef AudioDevices::openSpeaker() {
    const BuilderRef builder = newBuilder(AAUDIO_DIRECTION_OUTPUT, 2);
    if (!builder) return nullptr;
    auto device = std::make_unique<AAudioDevice>(*this);
    AAudioStreamBuilder_setUsage(builder.get(), AAUDIO_USAGE_MEDIA);
    AAudioStreamBuilder_setContentType(builder.get(), AAUDIO_CONTENT_TYPE_MOVIE);
    AAudioStreamBuilder_setDataCallback(builder.get(), &AAudioDevice::onPlay, device.get());
    AAudioStreamBuilder_setErrorCallback(builder.get(), &AAudioDevice::onSpeakerError,
                                         device.get());
    if (!device->open(builder.get(), "a saída")) return nullptr;
    // Dois ciclos do hardware são o menor atraso seguro. onPlay() amplia se houver falhas.
    const std::int32_t burst = AAudioStream_getFramesPerBurst(device->stream);
    AAudioStream_setBufferSizeInFrames(device->stream, burst * 2);
    if (AAudioStream_requestStart(device->stream) != AAUDIO_OK) return nullptr;
    log::info("som", "saída aberta com {} amostras por ciclo", burst);
    return device;
}

AudioDevices::DeviceRef AudioDevices::openMicrophone() {
    const BuilderRef builder = newBuilder(AAUDIO_DIRECTION_INPUT, 1);
    if (!builder) return nullptr;
    auto device = std::make_unique<AAudioDevice>(*this);
    // Origem tratada pelo Android para conversa: redução de eco e de ruído.
    AAudioStreamBuilder_setInputPreset(builder.get(), AAUDIO_INPUT_PRESET_VOICE_COMMUNICATION);
    AAudioStreamBuilder_setSessionId(builder.get(),
                                     static_cast<aaudio_session_id_t>(AAUDIO_SESSION_ID_ALLOCATE));
    AAudioStreamBuilder_setDataCallback(builder.get(), &AAudioDevice::onRecord, device.get());
    AAudioStreamBuilder_setErrorCallback(builder.get(), &AAudioDevice::onMicrophoneError,
                                         device.get());
    if (!device->open(builder.get(), "o microfone")) return nullptr;
    if (AAudioStream_requestStart(device->stream) != AAUDIO_OK) return nullptr;
    hooks_.microphoneOpened(AAudioStream_getSessionId(device->stream));
    return device;
}

} // namespace md::android
