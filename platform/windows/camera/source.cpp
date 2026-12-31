#include "source.hpp"

#include <utility>

#include "md/windows/camera_source.hpp"

namespace md::win {
namespace {

// Eventos de início e de fim levam o instante em que aconteceram.
PROPVARIANT now() {
    PROPVARIANT time{};
    time.vt = VT_I8;
    time.hVal.QuadPart = ::MFGetSystemTime();
    return time;
}

} // namespace

HRESULT CameraSource::create(IMFAttributes* given, Com<CameraSource>& source) {
    source.Attach(new CameraSource);
    return source->describe(given);
}

HRESULT CameraSource::describe(IMFAttributes* given) {
    HRESULT result = prepare();
    if (SUCCEEDED(result)) result = given->CopyAllItems(attributes_.Get());
    if (FAILED(result)) return result;

    wchar_t* text = nullptr;
    UINT32 length = 0;
    result = given->GetAllocatedString(kCameraPipe, &text, &length);
    if (FAILED(result)) return result;
    std::wstring pipe(text, length);
    ::CoTaskMemFree(text);
    if (!isCameraPipe(pipe)) return E_INVALIDARG;

    Com<IMFStreamDescriptor> stream;
    result = CameraStream::create(this, std::move(pipe), stream_);
    if (SUCCEEDED(result)) result = stream_->GetStreamDescriptor(stream.GetAddressOf());
    if (FAILED(result)) return result;
    return ::MFCreatePresentationDescriptor(1, stream.GetAddressOf(), descriptor_.GetAddressOf());
}

bool CameraSource::ended() {
    const std::lock_guard lock(mutex_);
    return !descriptor_;
}

// ---- IMFMediaSource2 ----

STDMETHODIMP CameraSource::GetCharacteristics(DWORD* characteristics) {
    if (characteristics == nullptr) return E_POINTER;
    *characteristics = MFMEDIASOURCE_IS_LIVE;
    return ended() ? MF_E_SHUTDOWN : S_OK;
}

STDMETHODIMP CameraSource::CreatePresentationDescriptor(IMFPresentationDescriptor** descriptor) {
    if (descriptor == nullptr) return E_POINTER;
    const std::lock_guard lock(mutex_);
    return descriptor_ ? descriptor_->Clone(descriptor) : MF_E_SHUTDOWN;
}

STDMETHODIMP CameraSource::Start(IMFPresentationDescriptor* chosen, const GUID* timeFormat,
                                 const PROPVARIANT* position) {
    if (chosen == nullptr || position == nullptr) return E_POINTER;
    if (timeFormat != nullptr && *timeFormat != GUID_NULL) return MF_E_UNSUPPORTED_TIME_FORMAT;
    const std::lock_guard lock(mutex_);
    if (!descriptor_) return MF_E_SHUTDOWN;

    BOOL selected = FALSE;
    Com<IMFStreamDescriptor> stream;
    HRESULT result = chosen->GetStreamDescriptorByIndex(0, &selected, stream.GetAddressOf());
    if (FAILED(result)) return result;
    if (selected != FALSE && !stream_->started()) {
        Com<IMFMediaTypeHandler> handler;
        Com<IMFMediaType> type;
        result = stream->GetMediaTypeHandler(handler.GetAddressOf());
        if (SUCCEEDED(result)) result = handler->GetCurrentMediaType(type.GetAddressOf());
        if (SUCCEEDED(result)) result = descriptor_->SelectStream(0);
        // Assim que o vídeo é anunciado, já podem chegar pedidos de imagem.
        if (SUCCEEDED(result)) result = stream_->start(type.Get());
        if (SUCCEEDED(result)) {
            result = announce(MENewStream, static_cast<IMFMediaStream*>(stream_.Get()));
        }
    } else if (selected == FALSE && stream_->started()) {
        descriptor_->DeselectStream(0);
        result = stream_->stop();
    }
    if (FAILED(result)) return result;
    const PROPVARIANT time = now();
    return announce(MESourceStarted, &time);
}

STDMETHODIMP CameraSource::Stop() {
    const std::lock_guard lock(mutex_);
    if (!descriptor_) return MF_E_SHUTDOWN;
    descriptor_->DeselectStream(0);
    if (stream_->started()) stream_->stop();
    const PROPVARIANT time = now();
    return announce(MESourceStopped, &time);
}

STDMETHODIMP CameraSource::Shutdown() {
    const std::lock_guard lock(mutex_);
    if (!descriptor_) return MF_E_SHUTDOWN;
    descriptor_.Reset();
    stream_->shutdown();
    return events_->Shutdown();
}

STDMETHODIMP CameraSource::GetSourceAttributes(IMFAttributes** attributes) {
    if (attributes == nullptr) return E_POINTER;
    return ended() ? MF_E_SHUTDOWN : attributes_.CopyTo(attributes);
}

STDMETHODIMP CameraSource::GetStreamAttributes(DWORD stream, IMFAttributes** attributes) {
    if (attributes == nullptr) return E_POINTER;
    if (stream != CameraStream::kId) return MF_E_INVALIDSTREAMNUMBER;
    if (ended()) return MF_E_SHUTDOWN;
    *attributes = stream_->attributes();
    (*attributes)->AddRef();
    return S_OK;
}

STDMETHODIMP CameraSource::SetMediaType(DWORD stream, IMFMediaType* type) {
    if (type == nullptr) return E_POINTER;
    // Só existe um formato, e é nele que a câmera começa.
    return stream == CameraStream::kId ? S_OK : MF_E_INVALIDSTREAMNUMBER;
}

// ---- IMFGetService ----

STDMETHODIMP CameraSource::GetService(REFGUID, REFIID, void** object) {
    if (object == nullptr) return E_POINTER;
    *object = nullptr;
    return MF_E_UNSUPPORTED_SERVICE;
}

// ---- IMFSampleAllocatorControl ----

STDMETHODIMP CameraSource::SetDefaultAllocator(DWORD stream, IUnknown* allocator) {
    if (allocator == nullptr) return E_POINTER;
    if (stream != CameraStream::kId) return MF_E_INVALIDSTREAMNUMBER;
    return ended() ? MF_E_SHUTDOWN : stream_->useAllocator(allocator);
}

STDMETHODIMP CameraSource::GetAllocatorUsage(DWORD stream, DWORD* input,
                                             SampleAllocatorUsage* usage) {
    if (input == nullptr || usage == nullptr) return E_POINTER;
    if (stream != CameraStream::kId) return MF_E_INVALIDSTREAMNUMBER;
    *input = stream;
    // Na memória que o serviço de câmeras fornece, a imagem chega aos programas sem outra cópia.
    *usage = SampleAllocatorUsage::Provided;
    return S_OK;
}

} // namespace md::win
