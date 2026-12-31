#include "endpoints.hpp"

#include <algorithm>
#include <cwctype>
#include <vector>

#include <audiopolicy.h>
#include <functiondiscoverykeys_devpkey.h>

namespace md::win {
namespace {

Com<IMMDeviceEnumerator> enumerator() {
    enterCom();
    Com<IMMDeviceEnumerator> found;
    ::CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                       IID_PPV_ARGS(found.GetAddressOf()));
    return found;
}

std::wstring textOf(IPropertyStore* properties, const PROPERTYKEY& key) {
    PROPVARIANT value{};
    std::wstring text;
    if (SUCCEEDED(properties->GetValue(key, &value)) && value.vt == VT_LPWSTR) text = value.pwszVal;
    ::PropVariantClear(&value);
    return text;
}

struct Endpoint {
    std::wstring id;
    std::wstring name;    // "CABLE Output (VB-Audio Virtual Cable)"
    std::wstring adapter; // "VB-Audio Virtual Cable"
};

std::vector<Endpoint> cables(EDataFlow direction) {
    std::vector<Endpoint> result;
    const Com<IMMDeviceEnumerator> all = enumerator();
    Com<IMMDeviceCollection> found;
    UINT count = 0;
    if (!all ||
        FAILED(all->EnumAudioEndpoints(direction, DEVICE_STATE_ACTIVE, found.GetAddressOf())) ||
        FAILED(found->GetCount(&count))) {
        return result;
    }
    for (UINT i = 0; i < count; ++i) {
        Com<IMMDevice> device;
        Com<IPropertyStore> properties;
        if (FAILED(found->Item(i, device.GetAddressOf())) ||
            FAILED(device->OpenPropertyStore(STGM_READ, properties.GetAddressOf()))) {
            continue;
        }
        Endpoint each{idOf(device.Get()), textOf(properties.Get(), PKEY_Device_FriendlyName),
                      textOf(properties.Get(), PKEY_DeviceInterface_FriendlyName)};
        std::wstring lower = each.adapter;
        std::ranges::transform(lower, lower.begin(), [](wchar_t c) { return std::towlower(c); });
        if (lower.find(L"cable") != std::wstring::npos) result.push_back(std::move(each));
    }
    // A ordem em que o Windows os lista muda; esta, não.
    std::ranges::sort(result, {}, &Endpoint::name);
    return result;
}

} // namespace

std::wstring idOf(IMMDevice* device) {
    wchar_t* text = nullptr;
    if (FAILED(device->GetId(&text))) return {};
    std::wstring id = text;
    ::CoTaskMemFree(text);
    return id;
}

Com<IMMDevice> endpoint(const std::wstring& id) {
    const Com<IMMDeviceEnumerator> all = enumerator();
    Com<IMMDevice> device;
    if (!all) return nullptr;
    if (id.empty()) {
        all->GetDefaultAudioEndpoint(eRender, eConsole, device.GetAddressOf());
    } else {
        all->GetDevice(id.c_str(), device.GetAddressOf());
    }
    return device;
}

// Um mesmo programa pode instalar vários cabos, e as duas pontas de cada um têm em comum o adaptador e a
// posição entre as dele.
std::optional<VirtualCable> virtualCable(std::int32_t number) {
    const std::vector<Endpoint> inputs = cables(eRender);
    std::vector<Endpoint> outputs = cables(eCapture);
    std::int32_t position = 0;
    for (const Endpoint& input : inputs) {
        const auto output = std::ranges::find(outputs, input.adapter, &Endpoint::adapter);
        if (output == outputs.end()) continue;
        if (++position == number) return VirtualCable{input.id, output->id, output->name};
        outputs.erase(output);
    }
    return std::nullopt;
}

bool busy(const std::wstring& id) {
    const Com<IMMDevice> device = endpoint(id);
    Com<IAudioSessionManager2> manager;
    Com<IAudioSessionEnumerator> sessions;
    int count = 0;
    if (!device ||
        FAILED(device->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr,
                                reinterpret_cast<void**>(manager.GetAddressOf()))) ||
        FAILED(manager->GetSessionEnumerator(sessions.GetAddressOf())) ||
        FAILED(sessions->GetCount(&count))) {
        return false;
    }
    for (int i = 0; i < count; ++i) {
        Com<IAudioSessionControl> session;
        AudioSessionState state = AudioSessionStateInactive;
        if (SUCCEEDED(sessions->GetSession(i, session.GetAddressOf())) &&
            SUCCEEDED(session->GetState(&state)) && state == AudioSessionStateActive) {
            return true;
        }
    }
    return false;
}

} // namespace md::win
