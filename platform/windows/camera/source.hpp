// A câmera de um aparelho, com o seu único vídeo.
#pragma once

#include <mutex>

#include <mferror.h>

#include "stream.hpp"

namespace md::win {

class CameraSource final
    : public CameraObject<IMFMediaSource2, IMFGetService, IMFSampleAllocatorControl> {
  public:
    // `given` são os atributos que o Windows pôs na câmera, entre eles o nome do pipe da imagem.
    [[nodiscard]] static HRESULT create(IMFAttributes* given, Com<CameraSource>& source);
    [[nodiscard]] IMFAttributes* attributes() const { return attributes_.Get(); }
    [[nodiscard]] bool ended();

    STDMETHODIMP QueryInterface(REFIID id, void** object) override {
        return answer<IMFMediaSource2, IMFMediaSourceEx, IMFMediaSource, IMFMediaEventGenerator,
                      IMFGetService, IMFSampleAllocatorControl, IKsControl>(this, id, object);
    }

    // ---- IMFMediaSource2 ----
    STDMETHODIMP GetCharacteristics(DWORD* characteristics) override;
    STDMETHODIMP CreatePresentationDescriptor(IMFPresentationDescriptor** descriptor) override;
    STDMETHODIMP Start(IMFPresentationDescriptor* chosen, const GUID* timeFormat,
                       const PROPVARIANT* position) override;
    STDMETHODIMP Stop() override;
    STDMETHODIMP Pause() override { return MF_E_INVALID_STATE_TRANSITION; }
    STDMETHODIMP Shutdown() override;
    STDMETHODIMP GetSourceAttributes(IMFAttributes** attributes) override;
    STDMETHODIMP GetStreamAttributes(DWORD stream, IMFAttributes** attributes) override;
    // As imagens são desenhadas pelo processador, e a placa de vídeo não ajudaria.
    STDMETHODIMP SetD3DManager(IUnknown*) override { return S_OK; }
    STDMETHODIMP SetMediaType(DWORD stream, IMFMediaType* type) override;

    // ---- IMFGetService ----
    STDMETHODIMP GetService(REFGUID service, REFIID id, void** object) override;

    // ---- IMFSampleAllocatorControl ----
    STDMETHODIMP SetDefaultAllocator(DWORD stream, IUnknown* allocator) override;
    STDMETHODIMP GetAllocatorUsage(DWORD stream, DWORD* input,
                                   SampleAllocatorUsage* usage) override;

  private:
    CameraSource() = default;
    ~CameraSource() override = default;
    [[nodiscard]] HRESULT describe(IMFAttributes* given);

    std::mutex mutex_;
    Com<IMFPresentationDescriptor> descriptor_; // vazio depois de encerrada
    Com<CameraStream> stream_;
};

} // namespace md::win
