// Dispositivos de som pela OpenSL ES, para aparelhos anteriores ao Android 9. O atraso é um pouco maior
// que o da AAudio, e o sistema não informa a captura para ligar o cancelador de eco.
#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>

#include <SLES/OpenSLES.h>
#include <SLES/OpenSLES_Android.h>

#include "audio_devices.hpp"
#include "md/core/log.hpp"
#include "md/media/opus_codec.hpp"

namespace md::android {
namespace {

constexpr std::size_t kFrames = kSampleRate / 100; // blocos de 10 ms
constexpr SLuint32 kBlocks = 4;
constexpr float kFullScale = 32'767.0F;

struct ObjectDestroy {
    void operator()(SLObjectItf object) const { (*object)->Destroy(object); }
};
using ObjectRef = std::unique_ptr<const SLObjectItf_* const, ObjectDestroy>;

template <class Interface>
bool interfaceOf(const ObjectRef& object, SLInterfaceID id, Interface* out) {
    return (*object)->GetInterface(object.get(), id, static_cast<void*>(out)) == SL_RESULT_SUCCESS;
}

// Cria com `make` e prepara para uso. Nulo quando o Android recusa.
template <class Make>
ObjectRef realized(Make&& make) {
    SLObjectItf raw = nullptr;
    if (make(&raw) != SL_RESULT_SUCCESS || raw == nullptr) return nullptr;
    ObjectRef object(raw);
    if ((*raw)->Realize(raw, SL_BOOLEAN_FALSE) != SL_RESULT_SUCCESS) return nullptr;
    return object;
}

SLDataFormat_PCM pcm(SLuint32 channels, SLuint32 speakers) {
    return {SL_DATAFORMAT_PCM,           channels, SL_SAMPLINGRATE_48,
            SL_PCMSAMPLEFORMAT_FIXED_16, 16,       speakers,
            SL_BYTEORDER_LITTLEENDIAN};
}

// Blocos que se revezam na fila do Android: enquanto um toca, o próximo já está pronto.
template <std::size_t Samples>
struct Ring {
    std::array<std::array<std::int16_t, Samples>, kBlocks> blocks{};
    std::size_t next = 0;

    bool enqueue(SLAndroidSimpleBufferQueueItf queue) {
        const auto& block = blocks[next];
        next = (next + 1) % blocks.size();
        return (*queue)->Enqueue(queue, block.data(), sizeof(block)) == SL_RESULT_SUCCESS;
    }
};

struct Engine {
    ObjectRef object = realized(
        [](SLObjectItf* out) { return slCreateEngine(out, 0, nullptr, 0, nullptr, nullptr); });
    SLEngineItf calls = nullptr;

    [[nodiscard]] bool open() { return object && interfaceOf(object, SL_IID_ENGINE, &calls); }
};

} // namespace

struct AudioDevices::OpenSlPlayer final : Device {
    explicit OpenSlPlayer(AudioDevices& devices) : owner(devices) {}

    [[nodiscard]] bool open() {
        if (!engine.open()) return false;
        mix = realized([this](SLObjectItf* out) {
            return (*engine.calls)->CreateOutputMix(engine.calls, out, 0, nullptr, nullptr);
        });
        if (!mix) return false;
        SLDataLocator_AndroidSimpleBufferQueue from{SL_DATALOCATOR_ANDROIDSIMPLEBUFFERQUEUE,
                                                    kBlocks};
        SLDataFormat_PCM format = pcm(2, SL_SPEAKER_FRONT_LEFT | SL_SPEAKER_FRONT_RIGHT);
        SLDataSource source{&from, &format};
        SLDataLocator_OutputMix to{SL_DATALOCATOR_OUTPUTMIX, mix.get()};
        SLDataSink sink{&to, nullptr};
        const std::array ids{SL_IID_ANDROIDSIMPLEBUFFERQUEUE};
        const std::array<SLboolean, 1> required{SL_BOOLEAN_TRUE};
        player = realized([&](SLObjectItf* out) {
            return (*engine.calls)
                ->CreateAudioPlayer(engine.calls, out, &source, &sink, ids.size(), ids.data(),
                                    required.data());
        });
        SLPlayItf play = nullptr;
        if (!player || !interfaceOf(player, SL_IID_PLAY, &play) ||
            !interfaceOf(player, SL_IID_ANDROIDSIMPLEBUFFERQUEUE, &queue) ||
            (*queue)->RegisterCallback(queue, &onPlay, this) != SL_RESULT_SUCCESS) {
            return false;
        }
        // Os primeiros blocos são de silêncio; daí em diante cada um que termina pede outro.
        for (SLuint32 i = 0; i + 1 < kBlocks; ++i) (void)ring.enqueue(queue);
        return (*play)->SetPlayState(play, SL_PLAYSTATE_PLAYING) == SL_RESULT_SUCCESS;
    }

    static void onPlay(SLAndroidSimpleBufferQueueItf queue, void* self) {
        auto& device = *static_cast<OpenSlPlayer*>(self);
        device.owner.render(device.mixed);
        auto& block = device.ring.blocks[device.ring.next];
        std::transform(device.mixed.begin(), device.mixed.end(), block.begin(), [](float sample) {
            return static_cast<std::int16_t>(std::clamp(sample, -1.0F, 1.0F) * kFullScale);
        });
        if (!device.ring.enqueue(queue)) device.owner.speakerLost();
    }

    // Destruídos ao contrário: o tocador some antes do que ele usa, e espera o aviso em andamento.
    AudioDevices& owner;
    std::array<float, kFrames * 2> mixed{};
    Ring<kFrames * 2> ring;
    SLAndroidSimpleBufferQueueItf queue = nullptr;
    Engine engine;
    ObjectRef mix;
    ObjectRef player;
};

struct AudioDevices::OpenSlRecorder final : Device {
    explicit OpenSlRecorder(AudioDevices& devices) : owner(devices) {}

    [[nodiscard]] bool open() {
        if (!engine.open()) return false;
        SLDataLocator_IODevice from{SL_DATALOCATOR_IODEVICE, SL_IODEVICE_AUDIOINPUT,
                                    SL_DEFAULTDEVICEID_AUDIOINPUT, nullptr};
        SLDataSource source{&from, nullptr};
        SLDataLocator_AndroidSimpleBufferQueue to{SL_DATALOCATOR_ANDROIDSIMPLEBUFFERQUEUE, kBlocks};
        SLDataFormat_PCM format = pcm(1, SL_SPEAKER_FRONT_CENTER);
        SLDataSink sink{&to, &format};
        const std::array ids{SL_IID_ANDROIDSIMPLEBUFFERQUEUE, SL_IID_ANDROIDCONFIGURATION};
        const std::array<SLboolean, 2> required{SL_BOOLEAN_TRUE, SL_BOOLEAN_TRUE};
        recorder = realized([&](SLObjectItf* out) {
            const SLresult made =
                (*engine.calls)
                    ->CreateAudioRecorder(engine.calls, out, &source, &sink, ids.size(), ids.data(),
                                          required.data());
            if (made == SL_RESULT_SUCCESS) voice(*out);
            return made;
        });
        SLRecordItf record = nullptr;
        if (!recorder || !interfaceOf(recorder, SL_IID_RECORD, &record) ||
            !interfaceOf(recorder, SL_IID_ANDROIDSIMPLEBUFFERQUEUE, &queue) ||
            (*queue)->RegisterCallback(queue, &onRecord, this) != SL_RESULT_SUCCESS) {
            return false;
        }
        for (SLuint32 i = 0; i < kBlocks; ++i) (void)ring.enqueue(queue);
        return (*record)->SetRecordState(record, SL_RECORDSTATE_RECORDING) == SL_RESULT_SUCCESS;
    }

    // Origem tratada pelo Android para conversa: redução de eco e de ruído. Só vale antes de abrir.
    static void voice(SLObjectItf object) {
        SLAndroidConfigurationItf settings = nullptr;
        if ((*object)->GetInterface(object, SL_IID_ANDROIDCONFIGURATION,
                                    static_cast<void*>(&settings)) != SL_RESULT_SUCCESS) {
            return;
        }
        const SLuint32 preset = SL_ANDROID_RECORDING_PRESET_VOICE_COMMUNICATION;
        (void)(*settings)->SetConfiguration(settings, SL_ANDROID_KEY_RECORDING_PRESET, &preset,
                                            sizeof(preset));
    }

    static void onRecord(SLAndroidSimpleBufferQueueItf queue, void* self) {
        auto& device = *static_cast<OpenSlRecorder*>(self);
        // O bloco mais antigo da fila é o que acabou de encher, e volta para o fim dela.
        const auto& block = device.ring.blocks[device.ring.next];
        std::transform(block.begin(), block.end(), device.heard.begin(),
                       [](std::int16_t sample) { return static_cast<float>(sample) / kFullScale; });
        device.owner.capture(device.heard);
        if (!device.ring.enqueue(queue)) device.owner.microphoneLost();
    }

    AudioDevices& owner;
    std::array<float, kFrames> heard{};
    Ring<kFrames> ring;
    SLAndroidSimpleBufferQueueItf queue = nullptr;
    Engine engine;
    ObjectRef recorder;
};

AudioDevices::DeviceRef AudioDevices::openSpeaker() {
    auto device = std::make_unique<OpenSlPlayer>(*this);
    if (!device->open()) {
        log::warn("som", "falha ao abrir a saída");
        return nullptr;
    }
    log::info("som", "saída aberta com {} amostras por ciclo", kFrames);
    return device;
}

AudioDevices::DeviceRef AudioDevices::openMicrophone() {
    auto device = std::make_unique<OpenSlRecorder>(*this);
    if (device->open()) return device;
    log::warn("som", "falha ao abrir o microfone");
    return nullptr;
}

} // namespace md::android
