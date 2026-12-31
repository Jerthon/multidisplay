#include "sound.hpp"

#include <array>
#include <utility>

#include <avrt.h>
#include <ksmedia.h>

#include "endpoints.hpp"
#include "md/core/clock.hpp"
#include "md/core/log.hpp"
#include "md/media/beeps.hpp"
#include "md/media/opus_codec.hpp"
#include "md/system/test_tone.hpp"

namespace md::win {
namespace {

// Em décimos de microssegundo, como o Windows conta aqui.
constexpr REFERENCE_TIME kBuffer = 400'000;
// Sem som nenhum tocando, a captura não acorda sozinha.
constexpr DWORD kQuietMs = 500;
constexpr DWORD kRetryMs = 1'000;
constexpr DWORD kWantedMs = 250;

// O Windows converte de e para o formato da placa.
constexpr DWORD kConvert =
    AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;

WAVEFORMATEX formatOf(WORD channels) {
    WAVEFORMATEX format{};
    format.wFormatTag = WAVE_FORMAT_IEEE_FLOAT;
    format.nChannels = channels;
    format.nSamplesPerSec = kSampleRate;
    format.wBitsPerSample = 32;
    format.nBlockAlign = static_cast<WORD>(channels * sizeof(float));
    format.nAvgBytesPerSec = kSampleRate * format.nBlockAlign;
    return format;
}

// Um canal aberto, com o aviso de que há o que fazer.
struct Stream {
    Com<IAudioClient> client;
    Handle ready;
};

Stream openStream(IMMDevice* device, WORD channels, DWORD flags) {
    Stream stream;
    const WAVEFORMATEX format = formatOf(channels);
    // Este evento apaga-se sozinho a cada espera.
    Handle ready(::CreateEventW(nullptr, FALSE, FALSE, nullptr));
    Com<IAudioClient> client;
    if (FAILED(device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr,
                                reinterpret_cast<void**>(client.GetAddressOf()))) ||
        FAILED(client->Initialize(AUDCLNT_SHAREMODE_SHARED,
                                  AUDCLNT_STREAMFLAGS_EVENTCALLBACK | kConvert | flags, kBuffer, 0,
                                  &format, nullptr)) ||
        FAILED(client->SetEventHandle(ready.get()))) {
        return stream;
    }
    stream.client = std::move(client);
    stream.ready = std::move(ready);
    return stream;
}

// Prioridade de áudio para esta thread, dada pelo próprio Windows a quem a pede assim.
class RealtimeAudio {
  public:
    RealtimeAudio() {
        DWORD task = 0;
        handle_ = ::AvSetMmThreadCharacteristicsW(L"Pro Audio", &task);
    }
    ~RealtimeAudio() {
        if (handle_ != nullptr) ::AvRevertMmThreadCharacteristics(handle_);
    }
    RealtimeAudio(const RealtimeAudio&) = delete;
    RealtimeAudio& operator=(const RealtimeAudio&) = delete;

  private:
    HANDLE handle_ = nullptr;
};

} // namespace

// ---- O som deste computador ----

DesktopSound::DesktopSound(Sink sink) : sink_(std::move(sink)), thread_([this] { run(); }) {}

DesktopSound::~DesktopSound() {
    stopping_ = true;
    ::SetEvent(changed_.get());
    thread_.join();
}

void DesktopSound::setActive(bool active) {
    if (active_.exchange(active) != active) ::SetEvent(changed_.get());
}

void DesktopSound::run() {
    const RealtimeAudio priority;
    while (!stopping_) {
        ::ResetEvent(changed_.get());
        if (active_) listen();
        // Aberta, ela só para por uma troca de saída, e a nova pode ainda não existir.
        ::WaitForSingleObject(changed_.get(), active_ ? kRetryMs / 10 : INFINITE);
    }
}

void DesktopSound::listen() {
    const Com<IMMDevice> device = endpoint({});
    if (!device) return;
    const std::wstring id = idOf(device.Get());
    const Stream stream = openStream(device.Get(), 2, AUDCLNT_STREAMFLAGS_LOOPBACK);
    Com<IAudioCaptureClient> capture;
    if (!stream.client || FAILED(stream.client->GetService(IID_PPV_ARGS(capture.GetAddressOf()))) ||
        FAILED(stream.client->Start())) {
        return;
    }
    const std::array<HANDLE, 2> events{changed_.get(), stream.ready.get()};
    std::vector<float> silence;
    Micros checkedAt = SteadyClock::instance().now();
    while (true) {
        const DWORD event = ::WaitForMultipleObjects(2, events.data(), FALSE, kQuietMs);
        if (event == WAIT_OBJECT_0) break;
        UINT32 packet = 0;
        HRESULT result = S_OK;
        while (SUCCEEDED(result = capture->GetNextPacketSize(&packet)) && packet > 0) {
            BYTE* data = nullptr;
            UINT32 frames = 0;
            DWORD flags = 0;
            if (FAILED(result = capture->GetBuffer(&data, &frames, &flags, nullptr, nullptr)))
                break;
            const std::size_t samples = std::size_t{frames} * 2;
            if ((flags & AUDCLNT_BUFFERFLAGS_SILENT) != 0) {
                silence.resize(samples);
                sink_(silence);
            } else {
                sink_({reinterpret_cast<const float*>(data), samples});
            }
            capture->ReleaseBuffer(frames);
        }
        if (FAILED(result)) break; // a saída foi retirada ou mudou de formato
        // A pessoa pode ter escolhido outra saída.
        const Micros now = SteadyClock::instance().now();
        if (now - checkedAt < Millis{kQuietMs}) continue;
        checkedAt = now;
        const Com<IMMDevice> chosen = endpoint({});
        if (!chosen || idOf(chosen.Get()) != id) break;
    }
    stream.client->Stop();
}

// ---- O que nós tocamos ----

Playback::Playback(std::wstring endpoint, WORD channels, Source source,
                   std::function<bool()> wanted)
    : endpoint_(std::move(endpoint)), channels_(channels), source_(std::move(source)),
      wanted_(std::move(wanted)), thread_([this] { run(); }) {}

Playback::~Playback() {
    ::SetEvent(stop_.get());
    thread_.join();
}

void Playback::run() {
    const RealtimeAudio priority;
    do {
        if (!wanted_ || wanted_()) play();
    } while (::WaitForSingleObject(stop_.get(), kWantedMs) == WAIT_TIMEOUT);
}

void Playback::play() {
    const Com<IMMDevice> device = endpoint(endpoint_);
    if (!device) return;
    const Stream stream = openStream(device.Get(), channels_, 0);
    Com<IAudioRenderClient> render;
    UINT32 capacity = 0;
    if (!stream.client || FAILED(stream.client->GetBufferSize(&capacity)) ||
        FAILED(stream.client->GetService(IID_PPV_ARGS(render.GetAddressOf())))) {
        return;
    }
    const auto fill = [&] {
        UINT32 waiting = 0;
        BYTE* data = nullptr;
        if (FAILED(stream.client->GetCurrentPadding(&waiting))) return false;
        const UINT32 room = capacity - waiting;
        if (room == 0) return true;
        if (FAILED(render->GetBuffer(room, &data))) return false;
        source_({reinterpret_cast<float*>(data), std::size_t{room} * channels_});
        return SUCCEEDED(render->ReleaseBuffer(room, 0));
    };
    if (!fill() || FAILED(stream.client->Start())) return;
    const std::array<HANDLE, 2> events{stop_.get(), stream.ready.get()};
    Micros checkedAt = SteadyClock::instance().now();
    while (::WaitForMultipleObjects(2, events.data(), FALSE, kRetryMs) == WAIT_OBJECT_0 + 1 &&
           fill()) {
        const Micros now = SteadyClock::instance().now();
        if (!wanted_ || now - checkedAt < Millis{kWantedMs}) continue;
        checkedAt = now;
        if (!wanted_()) break;
    }
    stream.client->Stop();
}

} // namespace md::win

namespace md {

// ---- Teste de som ----

struct TestTone::Impl {
    explicit Impl(std::wstring speakers)
        : playback(std::move(speakers), 2, [this](std::span<float> out) { fill(out); }, nullptr) {}

    void fill(std::span<float> out) {
        for (std::size_t i = 0; i + 1 < out.size(); i += 2, ++position) {
            out[i] = out[i + 1] = beepAt(position);
        }
    }

    std::size_t position = 0;
    win::Playback playback; // por último: a thread dele usa o anterior
};

TestTone::TestTone(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
TestTone::~TestTone() = default;

// O aparelho repete a saída padrão, e é nela que os bipes tocam.
std::unique_ptr<TestTone> TestTone::play(const std::string& /*speakers*/) {
    if (!win::endpoint({})) return nullptr;
    return std::unique_ptr<TestTone>(new TestTone(std::make_unique<Impl>(std::wstring{})));
}

} // namespace md
