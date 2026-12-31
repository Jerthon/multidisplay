// O que o Windows cria primeiro: guarda os atributos da câmera e só a abre quando alguém a usa.
#pragma once

#include <mutex>

#include "source.hpp"

namespace md::win {

class CameraActivator final : public ComObject<IMFActivate> {
  public:
    [[nodiscard]] static HRESULT create(Com<CameraActivator>& activator);

    STDMETHODIMP QueryInterface(REFIID id, void** object) override {
        return answer<IMFActivate, IMFAttributes>(this, id, object);
    }

    // ---- IMFActivate ----
    STDMETHODIMP ActivateObject(REFIID id, void** object) override;
    // Quem usa a câmera já a encerra, e encerrá-la outra vez por aqui a tiraria de outro programa.
    STDMETHODIMP ShutdownObject() override { return S_OK; }
    STDMETHODIMP DetachObject() override;

    // ---- IMFAttributes ----
    STDMETHODIMP GetItem(REFGUID key, PROPVARIANT* value) override {
        return attributes_->GetItem(key, value);
    }
    STDMETHODIMP GetItemType(REFGUID key, MF_ATTRIBUTE_TYPE* type) override {
        return attributes_->GetItemType(key, type);
    }
    STDMETHODIMP CompareItem(REFGUID key, REFPROPVARIANT value, BOOL* result) override {
        return attributes_->CompareItem(key, value, result);
    }
    STDMETHODIMP Compare(IMFAttributes* other, MF_ATTRIBUTES_MATCH_TYPE type,
                         BOOL* result) override {
        return attributes_->Compare(other, type, result);
    }
    STDMETHODIMP GetUINT32(REFGUID key, UINT32* value) override {
        return attributes_->GetUINT32(key, value);
    }
    STDMETHODIMP GetUINT64(REFGUID key, UINT64* value) override {
        return attributes_->GetUINT64(key, value);
    }
    STDMETHODIMP GetDouble(REFGUID key, double* value) override {
        return attributes_->GetDouble(key, value);
    }
    STDMETHODIMP GetGUID(REFGUID key, GUID* value) override {
        return attributes_->GetGUID(key, value);
    }
    STDMETHODIMP GetStringLength(REFGUID key, UINT32* length) override {
        return attributes_->GetStringLength(key, length);
    }
    STDMETHODIMP GetString(REFGUID key, WCHAR* value, UINT32 size, UINT32* length) override {
        return attributes_->GetString(key, value, size, length);
    }
    STDMETHODIMP GetAllocatedString(REFGUID key, WCHAR** value, UINT32* length) override {
        return attributes_->GetAllocatedString(key, value, length);
    }
    STDMETHODIMP GetBlobSize(REFGUID key, UINT32* size) override {
        return attributes_->GetBlobSize(key, size);
    }
    STDMETHODIMP GetBlob(REFGUID key, UINT8* value, UINT32 capacity, UINT32* size) override {
        return attributes_->GetBlob(key, value, capacity, size);
    }
    STDMETHODIMP GetAllocatedBlob(REFGUID key, UINT8** value, UINT32* size) override {
        return attributes_->GetAllocatedBlob(key, value, size);
    }
    STDMETHODIMP GetUnknown(REFGUID key, REFIID id, void** value) override {
        return attributes_->GetUnknown(key, id, value);
    }
    STDMETHODIMP SetItem(REFGUID key, REFPROPVARIANT value) override {
        return attributes_->SetItem(key, value);
    }
    STDMETHODIMP DeleteItem(REFGUID key) override { return attributes_->DeleteItem(key); }
    STDMETHODIMP DeleteAllItems() override { return attributes_->DeleteAllItems(); }
    STDMETHODIMP SetUINT32(REFGUID key, UINT32 value) override {
        return attributes_->SetUINT32(key, value);
    }
    STDMETHODIMP SetUINT64(REFGUID key, UINT64 value) override {
        return attributes_->SetUINT64(key, value);
    }
    STDMETHODIMP SetDouble(REFGUID key, double value) override {
        return attributes_->SetDouble(key, value);
    }
    STDMETHODIMP SetGUID(REFGUID key, REFGUID value) override {
        return attributes_->SetGUID(key, value);
    }
    STDMETHODIMP SetString(REFGUID key, const WCHAR* value) override {
        return attributes_->SetString(key, value);
    }
    STDMETHODIMP SetBlob(REFGUID key, const UINT8* value, UINT32 size) override {
        return attributes_->SetBlob(key, value, size);
    }
    STDMETHODIMP SetUnknown(REFGUID key, IUnknown* value) override {
        return attributes_->SetUnknown(key, value);
    }
    STDMETHODIMP LockStore() override { return attributes_->LockStore(); }
    STDMETHODIMP UnlockStore() override { return attributes_->UnlockStore(); }
    STDMETHODIMP GetCount(UINT32* count) override { return attributes_->GetCount(count); }
    STDMETHODIMP GetItemByIndex(UINT32 index, GUID* key, PROPVARIANT* value) override {
        return attributes_->GetItemByIndex(index, key, value);
    }
    STDMETHODIMP CopyAllItems(IMFAttributes* target) override {
        return attributes_->CopyAllItems(target);
    }

  private:
    CameraActivator() = default;
    ~CameraActivator() override = default;

    Com<IMFAttributes> attributes_;
    std::mutex mutex_;
    Com<CameraSource> source_;
};

} // namespace md::win
