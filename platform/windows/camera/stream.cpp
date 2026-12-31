#include "stream.hpp"

#include <algorithm>
#include <utility>

#include <mferror.h>

#include "md/windows/media_foundation.hpp"

namespace md::win {
namespace {

// Quantas imagens podem estar ao mesmo tempo com os programas.
constexpr DWORD kSamples = 10;
constexpr LONGLONG kDuration = 10'000'000 / kCameraFps;
// Sem imagem nova, a última se repete: um programa que não recebe nada acha que a câmera travou.
constexpr std::chrono::milliseconds kRepeat{100};

// Entre imagens do mesmo tamanho, cada uma com a sua folga no fim das linhas.
void copy(const pixels::Nv12& from, const pixels::Nv12& to) {
    const auto width = static_cast<std::size_t>(from.size.width);
    const auto height = static_cast<std::size_t>(from.size.height);
    for (std::size_t line = 0; line < height; ++line) {
        std::copy_n(from.luma + line * from.stride, width, to.luma + line * to.stride);
    }
    for (std::size_t line = 0; line < height / 2; ++line) {
        std::copy_n(from.chroma + line * from.stride, width, to.chroma + line * to.stride);
    }
}

} // namespace

HRESULT CameraStream::create(IMFMediaSource* source, std::wstring pipe, Com<CameraStream>& stream) {
    stream.Attach(new CameraStream(source, std::move(pipe)));
    return stream->describe();
}

HRESULT CameraStream::describe() {
    if (const HRESULT result = prepare(); FAILED(result)) return result;
    const Com<IMFMediaType> type = imageType(kCameraSize, kCameraFps);
    if (!type) return E_OUTOFMEMORY;
    type->SetUINT32(MF_MT_ALL_SAMPLES_INDEPENDENT, TRUE);
    type->SetUINT32(MF_MT_FIXED_SIZE_SAMPLES, TRUE);
    type->SetUINT32(MF_MT_DEFAULT_STRIDE, static_cast<UINT32>(kCameraSize.width));
    type->SetUINT32(MF_MT_SAMPLE_SIZE, static_cast<UINT32>(kCameraFrame));
    type->SetUINT32(MF_MT_AVG_BITRATE, static_cast<UINT32>(kCameraFrame * 8 * kCameraFps));

    Com<IMFMediaTypeHandler> handler;
    IMFMediaType* types[] = {type.Get()};
    HRESULT result = ::MFCreateStreamDescriptor(kId, 1, types, descriptor_.GetAddressOf());
    if (SUCCEEDED(result)) result = descriptor_->GetMediaTypeHandler(handler.GetAddressOf());
    if (SUCCEEDED(result)) result = handler->SetCurrentMediaType(type.Get());
    // Sem alguém que forneça a memória das imagens, a própria câmera cuida disso.
    if (SUCCEEDED(result)) {
        result = ::MFCreateVideoSampleAllocatorEx(IID_PPV_ARGS(allocator_.GetAddressOf()));
    }
    if (FAILED(result)) return result;
    // O serviço de câmeras procura isto nos dois lugares.
    for (IMFAttributes* const each :
         {attributes_.Get(), static_cast<IMFAttributes*>(descriptor_.Get())}) {
        each->SetGUID(kStreamCategory, kVideoCapture);
        each->SetUINT32(kStreamId, kId);
        each->SetUINT32(kStreamShared, TRUE);
        each->SetUINT32(kStreamFrameSourceTypes, kColorFrames);
    }
    type_ = type;
    image_.resize(kCameraFrame);
    pixels::blank(pixels::Nv12::over(image_, kCameraSize));
    return S_OK;
}

// ---- Para a câmera ----

HRESULT CameraStream::start(IMFMediaType* type) {
    const std::lock_guard control(control_);
    halt();
    {
        const std::lock_guard lock(mutex_);
        if (!descriptor_) return MF_E_SHUTDOWN;
        if (type != nullptr) type_ = type;
        const HRESULT result = allocator_->InitializeSampleAllocator(kSamples, type_.Get());
        if (FAILED(result)) return result;
        state_ = MF_STREAM_STATE_RUNNING;
        fresh_ = true;
        announce(MEStreamStarted); // antes da primeira imagem
    }
    thread_ = std::thread([this] { run(); });
    reader_ = std::make_unique<CameraReader>(pipe_, [this](Bytes& frame) {
        {
            const std::lock_guard lock(mutex_);
            image_.swap(frame);
            fresh_ = true;
        }
        wake_.notify_all();
    });
    return S_OK;
}

HRESULT CameraStream::stop() {
    const std::lock_guard control(control_);
    halt();
    {
        const std::lock_guard lock(mutex_);
        if (!descriptor_) return MF_E_SHUTDOWN;
        allocator_->UninitializeSampleAllocator();
        // A última imagem da pessoa não pode ser a primeira que o próximo programa vê.
        pixels::blank(pixels::Nv12::over(image_, kCameraSize));
    }
    return announce(MEStreamStopped);
}

void CameraStream::halt() {
    {
        const std::lock_guard lock(mutex_);
        state_ = MF_STREAM_STATE_STOPPED;
        requests_.clear();
    }
    wake_.notify_all();
    if (thread_.joinable()) thread_.join();
    reader_.reset();
}

void CameraStream::shutdown() {
    const std::lock_guard control(control_);
    halt();
    events_->Shutdown();
    const std::lock_guard lock(mutex_);
    source_.Reset();
    descriptor_.Reset();
}

bool CameraStream::started() {
    const std::lock_guard lock(mutex_);
    return state_ != MF_STREAM_STATE_STOPPED;
}

HRESULT CameraStream::useAllocator(IUnknown* allocator) {
    Com<IMFVideoSampleAllocator> given;
    if (const HRESULT result = allocator->QueryInterface(IID_PPV_ARGS(given.GetAddressOf()));
        FAILED(result)) {
        return result;
    }
    const std::lock_guard lock(mutex_);
    allocator_ = std::move(given);
    return S_OK;
}

// ---- IMFMediaStream2 ----

STDMETHODIMP CameraStream::GetMediaSource(IMFMediaSource** source) {
    if (source == nullptr) return E_POINTER;
    const std::lock_guard lock(mutex_);
    return source_ ? source_.CopyTo(source) : MF_E_SHUTDOWN;
}

STDMETHODIMP CameraStream::GetStreamDescriptor(IMFStreamDescriptor** descriptor) {
    if (descriptor == nullptr) return E_POINTER;
    const std::lock_guard lock(mutex_);
    return descriptor_ ? descriptor_.CopyTo(descriptor) : MF_E_SHUTDOWN;
}

STDMETHODIMP CameraStream::RequestSample(IUnknown* token) {
    {
        const std::lock_guard lock(mutex_);
        if (!descriptor_) return MF_E_SHUTDOWN;
        if (state_ == MF_STREAM_STATE_STOPPED) return MF_E_INVALIDREQUEST;
        requests_.emplace_back(token);
    }
    wake_.notify_all();
    return S_OK;
}

STDMETHODIMP CameraStream::SetStreamState(MF_STREAM_STATE state) {
    switch (state) {
    case MF_STREAM_STATE_STOPPED: return started() ? stop() : S_OK;
    case MF_STREAM_STATE_RUNNING:
        if (!started()) return start(nullptr);
        break;
    case MF_STREAM_STATE_PAUSED:
        if (!started()) return MF_E_INVALID_STATE_TRANSITION;
        break;
    default: return E_INVALIDARG;
    }
    const std::lock_guard lock(mutex_);
    state_ = state;
    return S_OK;
}

STDMETHODIMP CameraStream::GetStreamState(MF_STREAM_STATE* state) {
    if (state == nullptr) return E_POINTER;
    const std::lock_guard lock(mutex_);
    *state = state_;
    return S_OK;
}

// ---- Entrega ----

void CameraStream::run() {
    std::unique_lock lock(mutex_);
    while (state_ != MF_STREAM_STATE_STOPPED) {
        wake_.wait_for(lock, kRepeat, [this] {
            return state_ == MF_STREAM_STATE_STOPPED || (fresh_ && !requests_.empty());
        });
        if (state_ == MF_STREAM_STATE_RUNNING && !requests_.empty()) deliver();
        // Em pausa os pedidos ficam guardados, e a espera acima voltaria na mesma hora.
        if (state_ == MF_STREAM_STATE_PAUSED) fresh_ = false;
    }
}

void CameraStream::deliver() {
    // Se todas as imagens ainda estiverem com os programas, esta sai na repetição.
    fresh_ = false;
    Com<IMFSample> sample;
    if (FAILED(allocator_->AllocateSample(sample.GetAddressOf()))) return;
    {
        const MappedImage target(sample.Get(), kCameraSize, kCameraSize.height);
        if (!target.valid()) return;
        copy(pixels::Nv12::over(image_, kCameraSize), target.image());
    }
    sample->SetSampleTime(::MFGetSystemTime());
    sample->SetSampleDuration(kDuration);
    if (requests_.front()) sample->SetUnknown(MFSampleExtension_Token, requests_.front().Get());
    requests_.pop_front();
    announce(MEMediaSample, sample.Get());
}

} // namespace md::win
