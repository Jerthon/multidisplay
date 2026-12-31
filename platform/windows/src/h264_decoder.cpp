#include "h264_decoder.hpp"

#include <algorithm>
#include <utility>

#include <codecapi.h>
#include <mferror.h>

#include "md/core/log.hpp"
#include "md/media/h264.hpp"

namespace md::win {
namespace {

// Um terço de segundo a 30 fps. Mais do que isso já seria uma imagem atrasada.
constexpr std::size_t kMaxQueue = 8;
// O codec usa o instante só para ordenar, e os quadros já chegam na ordem.
constexpr Micros kStep{33'333};

Com<IMFSample> sampleOf(std::size_t capacity) {
    const MediaFoundation* const library = MediaFoundation::get();
    Com<IMFSample> sample;
    Com<IMFMediaBuffer> buffer;
    if (FAILED(library->createSample(sample.GetAddressOf())) ||
        FAILED(library->createBuffer(static_cast<DWORD>(capacity), buffer.GetAddressOf())) ||
        FAILED(sample->AddBuffer(buffer.Get()))) {
        return nullptr;
    }
    return sample;
}

} // namespace

std::unique_ptr<H264Decoder> H264Decoder::open(const VideoCodec& codec, Frame frame,
                                               std::function<void()> failed) {
    Com<IMFTransform> transform = create(codec, false);
    if (!transform) return nullptr;
    std::unique_ptr<H264Decoder> decoder(
        new H264Decoder(std::move(transform), std::move(frame), std::move(failed)));
    if (!decoder->configure()) {
        log::warn("câmera", "o decodificador {} não aceitou o vídeo", codec.label);
        return nullptr;
    }
    decoder->thread_ = std::thread([own = decoder.get()] { own->run(); });
    return decoder;
}

H264Decoder::H264Decoder(Com<IMFTransform> transform, Frame frame, std::function<void()> failed)
    : transform_(std::move(transform)), frame_(std::move(frame)), failed_(std::move(failed)) {}

H264Decoder::~H264Decoder() {
    {
        const std::lock_guard lock(mutex_);
        stopping_ = true;
    }
    wake_.notify_all();
    if (thread_.joinable()) thread_.join();
}

bool H264Decoder::configure() {
    // Sem isto, ele guarda vários quadros antes de entregar o primeiro.
    if (Com<IMFAttributes> options; SUCCEEDED(transform_->GetAttributes(options.GetAddressOf()))) {
        options->SetUINT32(CODECAPI_AVLowLatencyMode, TRUE);
    }
    Com<IMFMediaType> input;
    if (FAILED(MediaFoundation::get()->createType(input.GetAddressOf()))) return false;
    input->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    input->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_H264);
    input->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_MixedInterlaceOrProgressive);
    describeColors(input.Get());
    return SUCCEEDED(transform_->SetInputType(0, input.Get(), 0)) && chooseOutput() &&
           SUCCEEDED(transform_->ProcessMessage(MFT_MESSAGE_NOTIFY_BEGIN_STREAMING, 0)) &&
           SUCCEEDED(transform_->ProcessMessage(MFT_MESSAGE_NOTIFY_START_OF_STREAM, 0));
}

bool H264Decoder::chooseOutput() {
    Com<IMFMediaType> type;
    for (DWORD i = 0;; ++i) {
        GUID format{};
        if (FAILED(transform_->GetOutputAvailableType(0, i, type.ReleaseAndGetAddressOf()))) {
            return false;
        }
        if (SUCCEEDED(type->GetGUID(MF_MT_SUBTYPE, &format)) && format == MFVideoFormat_NV12) break;
    }
    MFT_OUTPUT_STREAM_INFO info{};
    if (FAILED(transform_->SetOutputType(0, type.Get(), 0)) ||
        FAILED(transform_->GetOutputStreamInfo(0, &info))) {
        return false;
    }
    UINT32 width = 0;
    UINT32 height = 0;
    MFGetAttributeSize(type.Get(), MF_MT_FRAME_SIZE, &width, &height);
    stored_ = {static_cast<std::int32_t>(width), static_cast<std::int32_t>(height)};
    MFVideoArea area{};
    UINT32 size = 0;
    const bool described = SUCCEEDED(type->GetBlob(
        MF_MT_MINIMUM_DISPLAY_APERTURE, reinterpret_cast<UINT8*>(&area), sizeof area, &size));
    // O recorte vem do vídeo, e ninguém garante que ele caiba na imagem.
    const bool fits = described && area.OffsetX.value >= 0 && area.OffsetY.value >= 0 &&
                      area.Area.cx > 0 && area.Area.cy > 0 &&
                      area.OffsetX.value + area.Area.cx <= stored_.width &&
                      area.OffsetY.value + area.Area.cy <= stored_.height;
    visible_ = fits ? area : MFVideoArea{{}, {}, {stored_.width, stored_.height}};
    output_.Reset();
    if ((info.dwFlags & MFT_OUTPUT_STREAM_PROVIDES_SAMPLES) != 0) return true;
    output_ = sampleOf(std::max<std::size_t>(info.cbSize, pixels::Nv12::bytes(stored_)));
    return output_ != nullptr;
}

bool H264Decoder::push(BytesView annexB) {
    {
        const std::lock_guard lock(mutex_);
        if (queue_.size() >= kMaxQueue) return false;
        queue_.emplace_back(annexB.begin(), annexB.end());
    }
    wake_.notify_all();
    return true;
}

void H264Decoder::run() {
    while (true) {
        Bytes next;
        {
            std::unique_lock lock(mutex_);
            wake_.wait(lock, [this] { return stopping_ || !queue_.empty(); });
            if (stopping_) return;
            next = std::move(queue_.front());
            queue_.pop_front();
        }
        if (decode(std::move(next))) continue;
        log::warn("câmera", "o decodificador parou de funcionar");
        return failed_();
    }
}

bool H264Decoder::decode(Bytes&& accessUnit) {
    // Quem não diz que manda os quadros em ordem faz o decodificador segurar alguns, por garantia.
    h264::completeParameters(accessUnit);
    const Com<IMFSample> input = sampleOf(accessUnit.size());
    Com<IMFMediaBuffer> buffer;
    BYTE* data = nullptr;
    if (!input || FAILED(input->GetBufferByIndex(0, buffer.GetAddressOf())) ||
        FAILED(buffer->Lock(&data, nullptr, nullptr))) {
        return false;
    }
    std::ranges::copy(accessUnit, data);
    buffer->Unlock();
    buffer->SetCurrentLength(static_cast<DWORD>(accessUnit.size()));
    input->SetSampleTime(toSampleTime(time_));
    input->SetSampleDuration(toSampleTime(kStep));
    time_ += kStep;
    // Um quadro danificado é descartado pelo próprio codec, e o vídeo segue.
    const HRESULT result = transform_->ProcessInput(0, input.Get(), 0);
    if (FAILED(result)) log::debug("câmera", "quadro recusado ({:#x})", static_cast<ULONG>(result));
    return drain();
}

bool H264Decoder::drain() {
    while (true) {
        if (output_) {
            Com<IMFMediaBuffer> buffer;
            if (SUCCEEDED(output_->GetBufferByIndex(0, buffer.GetAddressOf()))) {
                buffer->SetCurrentLength(0);
            }
        }
        MFT_OUTPUT_DATA_BUFFER ready{};
        ready.pSample = output_.Get();
        DWORD status = 0;
        const HRESULT result = transform_->ProcessOutput(0, 1, &ready, &status);
        if (ready.pEvents != nullptr) ready.pEvents->Release();
        Com<IMFSample> provided;
        if (!output_) provided.Attach(ready.pSample);
        if (result == MF_E_TRANSFORM_NEED_MORE_INPUT) return true;
        if (result == MF_E_TRANSFORM_STREAM_CHANGE) {
            if (!chooseOutput()) return false;
            continue;
        }
        if (FAILED(result)) return false;
        if (ready.pSample != nullptr) show(ready.pSample);
    }
}

void H264Decoder::show(IMFSample* sample) const {
    const MappedImage mapped(sample, stored_, stored_.height);
    if (!mapped.valid()) return;
    pixels::Nv12 image = mapped.image();
    // As cores existem para cada par de pontos.
    const auto x = static_cast<std::size_t>(visible_.OffsetX.value & ~1);
    const auto y = static_cast<std::size_t>(visible_.OffsetY.value & ~1);
    image.luma += y * image.stride + x;
    image.chroma += y / 2 * image.stride + x;
    image.size = {static_cast<std::int32_t>(visible_.Area.cx & ~1L),
                  static_cast<std::int32_t>(visible_.Area.cy & ~1L)};
    if (image.size.valid()) frame_(image);
}

} // namespace md::win
