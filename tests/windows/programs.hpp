// O que os programas de um Windows fazem com os dispositivos do MultiDisplay: tocar, gravar e filmar.
#pragma once

#include <chrono>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <span>
#include <string>
#include <thread>
#include <vector>

#include <audioclient.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>

#include "endpoints.hpp"
#include "md/media/opus_codec.hpp"
#include "md/windows/camera_pipe.hpp"
#include "md/windows/media_foundation.hpp"
#include "sound.hpp"

namespace md::test {

using win::Com;

// Uma nota contínua nos canais pedidos.
inline win::Playback::Source note(double frequency, WORD channels) {
    return [=, position = std::size_t{0}](std::span<float> out) mutable {
        for (std::size_t i = 0; i < out.size(); ++i) {
            const double time = static_cast<double>(position + i / channels) / kSampleRate;
            out[i] = static_cast<float>(0.5 * std::sin(2 * std::numbers::pi * frequency * time));
        }
        position += out.size() / channels;
    };
}

// Um programa que grava do microfone, como faria o de uma reunião.
class Recorder {
  public:
    explicit Recorder(const std::wstring& microphone) {
        const Com<IMMDevice> device = win::endpoint(microphone);
        WAVEFORMATEX format{};
        format.wFormatTag = WAVE_FORMAT_IEEE_FLOAT;
        format.nChannels = 1;
        format.nSamplesPerSec = kSampleRate;
        format.wBitsPerSample = 32;
        format.nBlockAlign = sizeof(float);
        format.nAvgBytesPerSec = kSampleRate * sizeof(float);
        ready_ = device &&
                 SUCCEEDED(device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr,
                                            reinterpret_cast<void**>(client_.GetAddressOf()))) &&
                 SUCCEEDED(client_->Initialize(AUDCLNT_SHAREMODE_SHARED,
                                               AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM |
                                                   AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY,
                                               5'000'000, 0, &format, nullptr)) &&
                 SUCCEEDED(client_->GetService(IID_PPV_ARGS(capture_.GetAddressOf()))) &&
                 SUCCEEDED(client_->Start());
    }
    ~Recorder() {
        if (ready_) client_->Stop();
    }
    Recorder(const Recorder&) = delete;
    Recorder& operator=(const Recorder&) = delete;

    [[nodiscard]] bool ready() const { return ready_; }
    // Grava até ter o tanto pedido ou desistir.
    [[nodiscard]] std::vector<float> listen(std::size_t wanted) const {
        std::vector<float> heard;
        for (int i = 0; ready_ && i < 500 && heard.size() < wanted; ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds{20});
            UINT32 packet = 0;
            while (SUCCEEDED(capture_->GetNextPacketSize(&packet)) && packet > 0) {
                BYTE* data = nullptr;
                UINT32 frames = 0;
                DWORD flags = 0;
                if (FAILED(capture_->GetBuffer(&data, &frames, &flags, nullptr, nullptr))) break;
                const auto* samples = reinterpret_cast<const float*>(data);
                heard.insert(heard.end(), samples, samples + frames);
                capture_->ReleaseBuffer(frames);
            }
        }
        return heard;
    }

  private:
    Com<IAudioClient> client_;
    Com<IAudioCaptureClient> capture_;
    bool ready_ = false;
};

// Média do componente V no que a câmera com este nome mostra depois de alguns quadros: 128 é cinza;
// vermelho passa de 200. Zero quando nenhum programa a enxergaria.
inline double redness(const std::string& label) {
    Com<IMFAttributes> wanted;
    IMFActivate** found = nullptr;
    UINT32 count = 0;
    ::MFCreateAttributes(wanted.GetAddressOf(), 1);
    wanted->SetGUID(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE,
                    MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID);
    if (FAILED(::MFEnumDeviceSources(wanted.Get(), &found, &count))) return 0;
    Com<IMFMediaSource> source;
    for (UINT32 i = 0; i < count; ++i) {
        wchar_t* name = nullptr;
        UINT32 length = 0;
        found[i]->GetAllocatedString(MF_DEVSOURCE_ATTRIBUTE_FRIENDLY_NAME, &name, &length);
        // O Windows acrescenta ao nome que a câmera é virtual.
        if (name != nullptr && std::wstring_view(name).starts_with(win::wide(label)) && !source) {
            found[i]->ActivateObject(IID_PPV_ARGS(source.GetAddressOf()));
        }
        ::CoTaskMemFree(name);
        found[i]->Release();
    }
    ::CoTaskMemFree(found);
    Com<IMFSourceReader> reader;
    if (!source || FAILED(::MFCreateSourceReaderFromMediaSource(source.Get(), nullptr,
                                                                reader.GetAddressOf()))) {
        return 0;
    }
    double average = 0;
    for (int i = 0; i < 30; ++i) {
        DWORD flags = 0;
        Com<IMFSample> sample;
        if (FAILED(reader->ReadSample(MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0, nullptr, &flags,
                                      nullptr, sample.GetAddressOf()))) {
            break;
        }
        if (!sample) continue;
        const win::MappedImage mapped(sample.Get(), win::kCameraSize, win::kCameraSize.height);
        if (!mapped.valid()) break;
        const pixels::Nv12& image = mapped.image();
        double sum = 0;
        for (std::int32_t y = 0; y < image.size.height / 2; ++y) {
            const std::uint8_t* line = image.chroma + static_cast<std::size_t>(y) * image.stride;
            for (std::int32_t x = 1; x < image.size.width; x += 2) sum += line[x];
        }
        average = sum / (image.size.width / 2.0 * image.size.height / 2.0);
    }
    source->Shutdown();
    return average;
}

} // namespace md::test
