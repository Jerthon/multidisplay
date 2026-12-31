// Objetos COM: posse automática dos do Windows e o que todos os nossos têm em comum.
#pragma once

#include <atomic>

#include <combaseapi.h>
#include <objbase.h>
#include <wrl/client.h>

namespace md::win {

template <class T>
using Com = Microsoft::WRL::ComPtr<T>;

// Põe todas as threads deste processo no mesmo ambiente do COM, sem que cada uma precise entrar nele, e
// um objeto criado em uma pode ser usado em outra. Basta a primeira chamada.
inline void enterCom() {
    [[maybe_unused]] static const HRESULT entered = [] {
        CO_MTA_USAGE_COOKIE cookie = nullptr;
        return ::CoIncrementMTAUsage(&cookie);
    }();
}

// Quantos objetos nossos ainda existem: enquanto houver algum, a biblioteca que os fez não pode sair da
// memória.
inline std::atomic<long> liveObjects{0};

// As interfaces do COM não têm destrutor virtual de propósito: quem destrói o objeto é ele mesmo.
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wnon-virtual-dtor"

// Um objeto nosso, com as interfaces que ele cumpre. O último Release() o destrói.
template <class... Interfaces>
class ComObject : public Interfaces... {
  public:
    ComObject(const ComObject&) = delete;
    ComObject& operator=(const ComObject&) = delete;
    STDMETHODIMP_(ULONG) AddRef() override { return ++references_; }
    STDMETHODIMP_(ULONG) Release() override {
        const ULONG left = --references_;
        if (left == 0) delete this;
        return left;
    }

  protected:
    ComObject() { ++liveObjects; }
    virtual ~ComObject() { --liveObjects; }

    // Entrega o objeto na forma pedida, se ela for uma destas. A primeira responde por IUnknown.
    template <class First, class... Others, class Object>
    static HRESULT answer(Object* object, REFIID id, void** result) {
        if (result == nullptr) return E_POINTER;
        *result = id == __uuidof(IUnknown) ? static_cast<First*>(object) : nullptr;
        const auto offer = [&]<class Interface>(Interface* interfaceOfObject) {
            if (id == __uuidof(Interface)) *result = interfaceOfObject;
        };
        offer(static_cast<First*>(object));
        (offer(static_cast<Others*>(object)), ...);
        if (*result == nullptr) return E_NOINTERFACE;
        object->AddRef();
        return S_OK;
    }

  private:
    std::atomic<ULONG> references_{1};
};

#pragma GCC diagnostic pop

} // namespace md::win
