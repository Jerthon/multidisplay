#include "monitors.hpp"

#include <algorithm>
#include <array>
#include <format>
#include <string>
#include <utility>
#include <vector>

#include <cfgmgr32.h>

#include "md/windows/win32.hpp"

namespace md::win {
namespace {

// Onde o driver procura os ajustes.
constexpr const wchar_t* kDriverKey = LR"(SOFTWARE\MikeTheTech\VirtualDisplayDriver)";
constexpr const wchar_t* kDriverFolder = L"VDDPATH";
constexpr const wchar_t* kSettingsFile = L"vdd_settings.xml";
// Listas do Windows terminam com um texto vazio.
constexpr const wchar_t kDriverId[] = L"MttVDD\0";
constexpr const wchar_t* kFamily = L"MultiDisplay";
constexpr const wchar_t* kDescription = L"Tela de aparelho do MultiDisplay";
// A primeira tela de todas espera o Windows instalar o driver nela.
constexpr DWORD kStartLimitMs = 20'000;
constexpr DWORD kStepMs = 50;

// Os cabeçalhos do MinGW não trazem swdevice.h.
struct CreateInfo {
    ULONG size;
    const wchar_t* instance;
    const wchar_t* hardware;
    const wchar_t* compatible;
    const GUID* container;
    ULONG capabilities;
    const wchar_t* description;
    const wchar_t* location;
    const SECURITY_DESCRIPTOR* security;
};
// Some quando o serviço a fecha, instala sem janelas e não existe sem o driver.
constexpr ULONG kCapabilities = 0x1 | 0x2 | 0x8;
using Created = void(WINAPI*)(SoftwareDevice*, HRESULT, void*, const wchar_t*);
using CreateDevice = HRESULT(WINAPI*)(const wchar_t*, const wchar_t*, const CreateInfo*, ULONG,
                                      const void*, Created, void*, SoftwareDevice**);
using CloseDevice = void(WINAPI*)(SoftwareDevice*);

template <class Function>
Function function(const char* name) {
    return reinterpret_cast<Function>(
        reinterpret_cast<void*>(::GetProcAddress(::GetModuleHandleW(L"cfgmgr32.dll"), name)));
}

void close(SoftwareDevice* device) {
    static const auto run = function<CloseDevice>("SwDeviceClose");
    if (device != nullptr) run(device);
}

std::wstring textAt(const wchar_t* key, const wchar_t* name) {
    std::array<wchar_t, 1024> text{};
    DWORD size = sizeof text;
    return ::RegGetValueW(HKEY_LOCAL_MACHINE, key, name, RRF_RT_REG_SZ, nullptr, text.data(),
                          &size) == ERROR_SUCCESS
               ? text.data()
               : L"";
}

bool sameFolder(const std::wstring& a, const std::wstring& b) {
    return ::CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1, TRUE) == CSTR_EQUAL;
}

// Espera o driver ligar a tela. A criação só diz que o dispositivo existe.
MonitorStatus started(const std::wstring& instance) {
    for (DWORD waited = 0; waited < kStartLimitMs; waited += kStepMs, ::Sleep(kStepMs)) {
        std::wstring id = instance;
        DEVINST device = 0;
        ULONG status = 0;
        ULONG problem = 0;
        if (::CM_Locate_DevNodeW(&device, id.data(), CM_LOCATE_DEVNODE_NORMAL) != CR_SUCCESS ||
            ::CM_Get_DevNode_Status(&status, &problem, device, 0) != CR_SUCCESS) {
            continue;
        }
        if ((status & DN_STARTED) != 0) return MonitorStatus::Ok;
        if ((status & DN_HAS_PROBLEM) == 0) continue;
        if (problem == CM_PROB_FAILED_INSTALL) return MonitorStatus::DriverMissing;
    }
    return MonitorStatus::Failed;
}

} // namespace

Monitors::~Monitors() {
    for (const auto& [number, monitor] : monitors_) close(monitor.device);
}

MonitorStatus Monitors::show(std::uint32_t number, Size size) {
    const std::lock_guard lock(mutex_);
    Monitor& monitor = monitors_[number];
    // Deitada e em pé, a tela é a mesma: as duas posições fazem parte dos modos dela.
    if (monitor.device != nullptr && (monitor.size == size || monitor.size == size.transposed())) {
        return MonitorStatus::Ok;
    }
    close(std::exchange(monitor.device, nullptr));
    monitor.size = size;
    MonitorStatus status = MonitorStatus::DriverTaken;
    if (claimDriver()) {
        status = writeSettings(size) ? create(number, monitor) : MonitorStatus::Failed;
    }
    if (status != MonitorStatus::Ok) {
        close(monitor.device);
        monitors_.erase(number);
    }
    return status;
}

void Monitors::remove(std::uint32_t number) {
    const std::lock_guard lock(mutex_);
    const auto found = monitors_.find(number);
    if (found == monitors_.end()) return;
    close(found->second.device);
    monitors_.erase(found);
}

// O driver atende a um conjunto de ajustes só, e trocar os de outro programa tiraria as telas dele.
bool Monitors::claimDriver() const {
    const std::wstring current = textAt(kDriverKey, kDriverFolder);
    if (sameFolder(current, folder_.native())) return true;
    std::error_code error;
    if (!current.empty() &&
        std::filesystem::exists(std::filesystem::path(current) / kSettingsFile, error)) {
        return false;
    }
    const std::wstring& ours = folder_.native();
    return ::RegSetKeyValueW(HKEY_LOCAL_MACHINE, kDriverKey, kDriverFolder, REG_SZ, ours.c_str(),
                             static_cast<DWORD>((ours.size() + 1) * sizeof(wchar_t))) ==
           ERROR_SUCCESS;
}

// O driver relê os modos a cada tela criada e passa a usá-los em todas. Por isso a lista traz os das que
// já existem, com os da nova na frente: o primeiro é o tamanho com que ela nasce. O que não é dito aqui
// fica desligado, inclusive os registros dele em disco e o ponteiro à parte da imagem.
bool Monitors::writeSettings(Size preferred) const {
    std::vector<Size> sizes{preferred, preferred.transposed()};
    for (const auto& [number, monitor] : monitors_) {
        for (const Size size : {monitor.size, monitor.size.transposed()}) {
            if (std::ranges::find(sizes, size) == sizes.end()) sizes.push_back(size);
        }
    }
    std::string text = "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n"
                       "<vdd_settings><monitors><count>1</count></monitors><resolutions>\n";
    for (const Size size : sizes) {
        text += std::format("<resolution><width>{}</width><height>{}</height>"
                            "<refresh_rate>60</refresh_rate></resolution>\n",
                            size.width, size.height);
    }
    text += "</resolutions></vdd_settings>\n";
    std::error_code error;
    std::filesystem::create_directories(folder_, error);
    const Handle file(::CreateFileW((folder_ / kSettingsFile).c_str(), GENERIC_WRITE,
                                    FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL,
                                    nullptr));
    DWORD written = 0;
    return file &&
           ::WriteFile(file.get(), text.data(), static_cast<DWORD>(text.size()), &written,
                       nullptr) != 0 &&
           written == text.size();
}

MonitorStatus Monitors::create(std::uint32_t number, Monitor& monitor) const {
    static const auto run = function<CreateDevice>("SwDeviceCreate");
    if (run == nullptr) return MonitorStatus::Failed;
    const std::wstring instance = std::to_wstring(number);
    const CreateInfo info{sizeof info,   instance.c_str(), kDriverId, kDriverId, nullptr,
                          kCapabilities, kDescription,     nullptr,   nullptr};
    // O Windows responde em outra thread, e só depois disso o dispositivo pode ser procurado.
    struct Answer {
        Handle ready = newEvent();
        HRESULT result = E_FAIL;
    } answer;
    const HRESULT requested = run(
        kFamily, LR"(HTREE\ROOT\0)", &info, 0, nullptr,
        [](SoftwareDevice*, HRESULT result, void* context, const wchar_t*) {
            auto* const target = static_cast<Answer*>(context);
            target->result = result;
            ::SetEvent(target->ready.get());
        },
        &answer, &monitor.device);
    if (FAILED(requested)) return MonitorStatus::Failed;
    ::WaitForSingleObject(answer.ready.get(), INFINITE);
    if (FAILED(answer.result)) return MonitorStatus::Failed;
    return started(Monitors::instance(number));
}

std::wstring Monitors::instance(std::uint32_t number) {
    return std::format(L"SWD\\{}\\{}", kFamily, number);
}

void Monitors::forget(const std::filesystem::path& folder) {
    if (sameFolder(textAt(kDriverKey, kDriverFolder), folder.native())) {
        ::RegDeleteKeyValueW(HKEY_LOCAL_MACHINE, kDriverKey, kDriverFolder);
    }
    std::error_code error;
    std::filesystem::remove(folder / kSettingsFile, error);
    std::filesystem::remove(folder, error);
}

} // namespace md::win
