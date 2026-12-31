#include "activator.hpp"

#include <mfapi.h>
#include <mftransform.h>

#include "md/windows/camera_source.hpp"

namespace md::win {
namespace {

// O modo comum de uma webcam, o único que esta tem. Sem ele declarado, a câmera do Windows não oferece
// vídeo em alguns programas; se declarar falhar, os outros continuam funcionando.
void describeProfiles(IMFAttributes* attributes) {
    Com<IMFSensorProfileCollection> profiles;
    Com<IMFSensorProfile> common;
    if (SUCCEEDED(::MFCreateSensorProfileCollection(profiles.GetAddressOf())) &&
        SUCCEEDED(::MFCreateSensorProfile(kLegacyProfile, 0, nullptr, common.GetAddressOf())) &&
        SUCCEEDED(common->AddProfileFilter(CameraStream::kId, L"((RES==;FRT<=30,1;SUT==))")) &&
        SUCCEEDED(profiles->AddProfile(common.Get()))) {
        attributes->SetUnknown(kProfileCollection, profiles.Get());
    }
}

} // namespace

HRESULT CameraActivator::create(Com<CameraActivator>& activator) {
    activator.Attach(new CameraActivator);
    IMFAttributes* attributes = nullptr;
    HRESULT result = ::MFCreateAttributes(&attributes, 4);
    if (FAILED(result)) return result;
    activator->attributes_.Attach(attributes);
    result = attributes->SetUINT32(kProvideAssociatedCameras, TRUE);
    if (SUCCEEDED(result))
        result = attributes->SetGUID(MFT_TRANSFORM_CLSID_Attribute, kCameraClass);
    return result;
}

STDMETHODIMP CameraActivator::ActivateObject(REFIID id, void** object) {
    if (object == nullptr) return E_POINTER;
    *object = nullptr;
    const std::lock_guard lock(mutex_);
    // Encerrada, uma câmera não volta.
    if (!source_ || source_->ended()) {
        Com<CameraSource> source;
        if (const HRESULT result = CameraSource::create(attributes_.Get(), source);
            FAILED(result)) {
            return result;
        }
        describeProfiles(source->attributes());
        source_ = std::move(source);
    }
    return source_->QueryInterface(id, object);
}

STDMETHODIMP CameraActivator::DetachObject() {
    const std::lock_guard lock(mutex_);
    source_.Reset();
    return S_OK;
}

} // namespace md::win
