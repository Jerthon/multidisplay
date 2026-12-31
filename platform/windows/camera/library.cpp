// Portas de entrada da biblioteca, chamadas pelo COM do Windows.
#include <unknwn.h>

#include "activator.hpp"
#include "md/windows/camera_source.hpp"

namespace {

using md::win::Com;

class Factory final : public md::win::ComObject<IClassFactory> {
  public:
    STDMETHODIMP QueryInterface(REFIID id, void** object) override {
        return answer<IClassFactory>(this, id, object);
    }
    STDMETHODIMP CreateInstance(IUnknown* outer, REFIID id, void** object) override {
        if (object == nullptr) return E_POINTER;
        *object = nullptr;
        if (outer != nullptr) return CLASS_E_NOAGGREGATION;
        Com<md::win::CameraActivator> activator;
        const HRESULT result = md::win::CameraActivator::create(activator);
        return FAILED(result) ? result : activator->QueryInterface(id, object);
    }
    STDMETHODIMP LockServer(BOOL lock) override {
        md::win::liveObjects += lock != FALSE ? 1 : -1;
        return S_OK;
    }

  private:
    ~Factory() override = default;
};

} // namespace

STDAPI DllGetClassObject(REFCLSID wanted, REFIID id, void** object) {
    if (object == nullptr) return E_POINTER;
    *object = nullptr;
    if (wanted != md::win::kCameraClass) return CLASS_E_CLASSNOTAVAILABLE;
    Com<Factory> factory;
    factory.Attach(new Factory);
    return factory->QueryInterface(id, object);
}

STDAPI DllCanUnloadNow() {
    return md::win::liveObjects == 0 ? S_OK : S_FALSE;
}
