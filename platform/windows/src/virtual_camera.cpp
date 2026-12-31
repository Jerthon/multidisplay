#include "virtual_camera.hpp"

#include <format>
#include <utility>

#include <devpropdef.h>

#include "md/core/log.hpp"
#include "md/windows/camera_source.hpp"
#include "md/windows/media_foundation.hpp"
#include "md/windows/win32.hpp"

namespace md::win {

// O MinGW ainda não declara esta interface do Windows 11.
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wnon-virtual-dtor"
struct IMFVirtualCamera : public IMFAttributes {
    virtual HRESULT STDMETHODCALLTYPE AddDeviceSourceInfo(const wchar_t* source) = 0;
    virtual HRESULT STDMETHODCALLTYPE AddProperty(const DEVPROPKEY* key, DEVPROPTYPE type,
                                                  const BYTE* data, ULONG size) = 0;
    virtual HRESULT STDMETHODCALLTYPE AddRegistryEntry(const wchar_t* name, const wchar_t* path,
                                                       DWORD type, const BYTE* data,
                                                       ULONG size) = 0;
    virtual HRESULT STDMETHODCALLTYPE Start(IMFAsyncCallback* callback) = 0;
    virtual HRESULT STDMETHODCALLTYPE Stop() = 0;
    virtual HRESULT STDMETHODCALLTYPE Remove() = 0;
    virtual HRESULT STDMETHODCALLTYPE GetMediaSource(IMFMediaSource** source) = 0;
    virtual HRESULT STDMETHODCALLTYPE SendCameraProperty(REFGUID set, ULONG id, ULONG flags,
                                                         void* payload, ULONG payloadSize,
                                                         void* data, ULONG dataSize,
                                                         ULONG* written) = 0;
    virtual HRESULT STDMETHODCALLTYPE CreateSyncEvent(REFGUID set, ULONG id, ULONG flags,
                                                      HANDLE event, IUnknown** object) = 0;
    virtual HRESULT STDMETHODCALLTYPE CreateSyncSemaphore(REFGUID set, ULONG id, ULONG flags,
                                                          HANDLE semaphore, LONG adjustment,
                                                          IUnknown** object) = 0;
    virtual HRESULT STDMETHODCALLTYPE Shutdown() = 0;
};
#pragma GCC diagnostic pop

namespace {

// Uma câmera feita por programa, que existe enquanto ele a tiver e só aparece para a própria conta.
constexpr int kSoftwareCamera = 0;
constexpr int kWhileInUse = 0;
constexpr int kThisAccount = 0;

// O que falta nos Windows anteriores ao 11.
struct CameraFunctions {
    HRESULT(WINAPI* create)(int type, int lifetime, int access, const wchar_t* name,
                            const wchar_t* source, const GUID* categories, ULONG count,
                            IMFVirtualCamera** camera) = nullptr;
    HRESULT(WINAPI* isSupported)(int type, BOOL* supported) = nullptr;
};

const CameraFunctions& functions() {
    static const CameraFunctions found = [] {
        CameraFunctions result;
        HMODULE library =
            ::LoadLibraryExW(L"mfsensorgroup.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (library == nullptr) return result;
        const auto find = [library]<class Function>(const char* name, Function& function) {
            function = reinterpret_cast<Function>(
                reinterpret_cast<void*>(::GetProcAddress(library, name)));
        };
        find("MFCreateVirtualCamera", result.create);
        find("MFIsVirtualCameraTypeSupported", result.isSupported);
        return result;
    }();
    return found;
}

bool registered() {
    HKEY key = nullptr;
    const std::wstring path =
        std::format(LR"(SOFTWARE\Classes\CLSID\{}\InprocServer32)", kCameraClassText);
    if (::RegOpenKeyExW(HKEY_LOCAL_MACHINE, path.c_str(), 0, KEY_READ | KEY_WOW64_64KEY, &key) !=
        ERROR_SUCCESS) {
        return false;
    }
    ::RegCloseKey(key);
    return true;
}

} // namespace

bool VirtualCamera::supported() {
    BOOL supported = FALSE;
    return MediaFoundation::get() != nullptr && functions().create != nullptr &&
           functions().isSupported != nullptr &&
           SUCCEEDED(functions().isSupported(kSoftwareCamera, &supported)) && supported != FALSE &&
           registered();
}

std::unique_ptr<VirtualCamera> VirtualCamera::open(const std::string& label,
                                                   const std::wstring& pipe) {
    Com<IMFVirtualCamera> camera;
    HRESULT result =
        functions().create(kSoftwareCamera, kWhileInUse, kThisAccount, wide(label).c_str(),
                           kCameraClassText, nullptr, 0, camera.GetAddressOf());
    if (SUCCEEDED(result)) result = camera->SetString(kCameraPipe, pipe.c_str());
    if (SUCCEEDED(result)) result = camera->Start(nullptr);
    if (FAILED(result)) {
        log::error("câmera", "o Windows recusou a câmera ({:#x})", static_cast<ULONG>(result));
        if (camera) camera->Remove();
        return nullptr;
    }
    return std::unique_ptr<VirtualCamera>(new VirtualCamera(std::move(camera)));
}

VirtualCamera::VirtualCamera(Com<IMFVirtualCamera> camera) : camera_(std::move(camera)) {}

// Shutdown() encerraria a imagem de quem ainda a usa sem tirar a câmera da lista.
VirtualCamera::~VirtualCamera() {
    camera_->Remove();
}

} // namespace md::win
