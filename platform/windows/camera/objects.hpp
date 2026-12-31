// O que a câmera e o vídeo dela têm em comum: avisam do que acontece por uma fila de eventos e não têm
// nenhum ajuste de imagem a oferecer.
#pragma once

#include <ks.h>
#include <ksmedia.h>
#include <ksproxy.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfobjects.h>

#include "md/windows/com.hpp"

// O MinGW declara a interface, mas não o identificador dela.
__CRT_UUID_DECL(IKsControl, 0x28f54685, 0x06fd, 0x11d2, 0xb2, 0x7a, 0x00, 0xa0, 0xc9, 0x22, 0x31,
                0x96)

namespace md::win {

template <class... Interfaces>
class CameraObject : public ComObject<Interfaces..., IKsControl> {
  public:
    // ---- IMFMediaEventGenerator ----
    STDMETHODIMP GetEvent(DWORD flags, IMFMediaEvent** event) override {
        return events_->GetEvent(flags, event);
    }
    STDMETHODIMP BeginGetEvent(IMFAsyncCallback* callback, IUnknown* state) override {
        return events_->BeginGetEvent(callback, state);
    }
    STDMETHODIMP EndGetEvent(IMFAsyncResult* result, IMFMediaEvent** event) override {
        return events_->EndGetEvent(result, event);
    }
    STDMETHODIMP QueueEvent(MediaEventType type, REFGUID extended, HRESULT status,
                            const PROPVARIANT* value) override {
        return events_->QueueEventParamVar(type, extended, status, value);
    }

    // ---- IKsControl ----
    STDMETHODIMP KsProperty(PKSPROPERTY, ULONG, void*, ULONG, ULONG*) override { return kNoSet; }
    STDMETHODIMP KsMethod(PKSMETHOD, ULONG, void*, ULONG, ULONG*) override { return kNoSet; }
    STDMETHODIMP KsEvent(PKSEVENT, ULONG, void*, ULONG, ULONG*) override { return kNoSet; }

  protected:
    // Só dá certo inteiro: quem cria confere isto antes de entregar o objeto.
    [[nodiscard]] HRESULT prepare() {
        const HRESULT result = ::MFCreateEventQueue(events_.GetAddressOf());
        return FAILED(result) ? result : ::MFCreateAttributes(attributes_.GetAddressOf(), 8);
    }
    HRESULT announce(MediaEventType type, const PROPVARIANT* value = nullptr) {
        return events_->QueueEventParamVar(type, GUID_NULL, S_OK, value);
    }
    HRESULT announce(MediaEventType type, IUnknown* value) {
        return events_->QueueEventParamUnk(type, GUID_NULL, S_OK, value);
    }

    Com<IMFMediaEventQueue> events_; // depois de encerrada, ela mesma responde que acabou
    Com<IMFAttributes> attributes_;

  private:
    static constexpr HRESULT kNoSet = HRESULT_FROM_WIN32(ERROR_SET_NOT_FOUND);
};

} // namespace md::win
