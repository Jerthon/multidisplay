// Serviço que cria as telas dos aparelhos. É a única parte do MultiDisplay com privilégios no Windows,
// não vê imagem, som nem rede, e só começa quando o agente de alguém pede uma tela.
#include <array>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>

#include <windows.h>

#include "driver.hpp"
#include "md/windows/monitor_pipe.hpp"
#include "md/windows/win32.hpp"
#include "monitors.hpp"
#include "server.hpp"

namespace {

using namespace md::win;

constexpr const wchar_t* kTitle = L"MultiDisplay: telas dos aparelhos";
constexpr const wchar_t* kDescription =
    L"Cria no Windows a tela de cada celular ou tablet conectado ao MultiDisplay. Só fica em "
    L"execução enquanto houver um.";
// Qualquer pessoa diante do computador pode começar o serviço e saber como ele está; só um
// administrador pode mudá-lo ou removê-lo.
constexpr const wchar_t* kPermissions =
    L"D:(A;;CCLCSWRPWPDTLOCRRC;;;SY)"
    L"(A;;CCDCLCSWRPWPDTLOCRSDRCWDWO;;;BA)(A;;CCLCSWRPLOCRRC;;;IU)";
constexpr DWORD kStopLimitMs = 15'000;
// O instalador distingue os dois casos: sem o driver, o resto do programa funciona.
constexpr int kFailed = 1;
constexpr int kDriverRefused = 2;

struct CloseService {
    void operator()(SC_HANDLE handle) const { ::CloseServiceHandle(handle); }
};
using Service = std::unique_ptr<std::remove_pointer_t<SC_HANDLE>, CloseService>;

std::filesystem::path program() {
    std::array<wchar_t, 32'768> path{};
    ::GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
    return path.data();
}

// As duas ficam ao lado do programa, em uma pasta em que só administradores escrevem.
std::filesystem::path settingsFolder() {
    return program().parent_path() / L"tela";
}
std::filesystem::path driverFile() {
    return program().parent_path() / L"driver" / L"MttVDD.inf";
}

// ---- Execução ----

HANDLE stopEvent() {
    static const Handle event = newEvent();
    return event.get();
}

void report(SERVICE_STATUS_HANDLE service, DWORD state) {
    SERVICE_STATUS status{};
    status.dwServiceType = SERVICE_WIN32_OWN_PROCESS;
    status.dwCurrentState = state;
    status.dwControlsAccepted =
        state == SERVICE_RUNNING ? SERVICE_ACCEPT_STOP | SERVICE_ACCEPT_SHUTDOWN : 0;
    ::SetServiceStatus(service, &status);
}

void WINAPI run(DWORD /*count*/, wchar_t** /*arguments*/) {
    const SERVICE_STATUS_HANDLE service = ::RegisterServiceCtrlHandlerExW(
        kMonitorService,
        [](DWORD control, DWORD, void*, void*) -> DWORD {
            if (control == SERVICE_CONTROL_INTERROGATE) return NO_ERROR;
            if (control != SERVICE_CONTROL_STOP && control != SERVICE_CONTROL_SHUTDOWN) {
                return ERROR_CALL_NOT_IMPLEMENTED;
            }
            ::SetEvent(stopEvent());
            return NO_ERROR;
        },
        nullptr);
    if (service == nullptr) return;
    report(service, SERVICE_RUNNING);
    {
        Monitors monitors(settingsFolder());
        Server({[&](std::uint32_t number, md::Size size) { return monitors.show(number, size); },
                [&](std::uint32_t number) { monitors.remove(number); }},
               stopEvent())
            .run();
    }
    report(service, SERVICE_STOPPED);
}

// ---- Instalação ----

bool install() {
    const Service manager(::OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CREATE_SERVICE));
    if (!manager) return false;
    const std::wstring command = L"\"" + program().native() + L"\"";
    Service service(::CreateServiceW(manager.get(), kMonitorService, kTitle, SERVICE_ALL_ACCESS,
                                     SERVICE_WIN32_OWN_PROCESS, SERVICE_DEMAND_START,
                                     SERVICE_ERROR_NORMAL, command.c_str(), nullptr, nullptr,
                                     nullptr, nullptr, nullptr));
    if (!service && ::GetLastError() == ERROR_SERVICE_EXISTS) {
        service.reset(::OpenServiceW(manager.get(), kMonitorService, SERVICE_ALL_ACCESS));
        if (service &&
            ::ChangeServiceConfigW(service.get(), SERVICE_NO_CHANGE, SERVICE_DEMAND_START,
                                   SERVICE_NO_CHANGE, command.c_str(), nullptr, nullptr, nullptr,
                                   nullptr, nullptr, kTitle) == 0) {
            return false;
        }
    }
    Permissions permissions(kPermissions);
    if (!service || !permissions.valid()) return false;
    SERVICE_DESCRIPTIONW description{const_cast<wchar_t*>(kDescription)};
    ::ChangeServiceConfig2W(service.get(), SERVICE_CONFIG_DESCRIPTION, &description);
    return ::SetServiceObjectSecurity(service.get(), DACL_SECURITY_INFORMATION,
                                      permissions.get()->lpSecurityDescriptor) != 0;
}

void stop(SC_HANDLE service) {
    SERVICE_STATUS status{};
    ::ControlService(service, SERVICE_CONTROL_STOP, &status);
    for (DWORD waited = 0; waited < kStopLimitMs; waited += 100, ::Sleep(100)) {
        if (::QueryServiceStatus(service, &status) == 0 ||
            status.dwCurrentState == SERVICE_STOPPED) {
            return;
        }
    }
}

bool uninstall() {
    const Service manager(::OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT));
    if (!manager) return false;
    const Service service(::OpenServiceW(manager.get(), kMonitorService,
                                         SERVICE_STOP | SERVICE_QUERY_STATUS | DELETE));
    const bool absent = !service && ::GetLastError() == ERROR_SERVICE_DOES_NOT_EXIST;
    if (service) stop(service.get());
    // Só depois de as telas sumirem o driver deixa de precisar dos ajustes.
    Monitors::forget(settingsFolder());
    return absent || (service && ::DeleteService(service.get()) != 0);
}

int usage() {
    std::fputs("Uso: multidisplay-service --instalar | --remover | --remover-driver\n", stderr);
    return kFailed;
}

} // namespace

int wmain(int count, wchar_t** arguments) {
    // Uma biblioteca plantada em outra pasta nunca é carregada com os privilégios do serviço.
    ::SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32);
    const std::wstring_view option = count > 1 ? arguments[1] : L"";
    if (option == L"--instalar") {
        return !install() ? kFailed : !driver::add(driverFile()) ? kDriverRefused : 0;
    }
    if (option == L"--remover") return uninstall() ? 0 : kFailed;
    // Separado porque uma atualização troca o serviço e mantém o driver, sem pedir de novo a confirmação.
    if (option == L"--remover-driver") return driver::remove() ? 0 : kFailed;
    if (!option.empty()) return usage();
    std::array<wchar_t, 32> name{};
    std::wstring_view(kMonitorService).copy(name.data(), name.size() - 1);
    const std::array<SERVICE_TABLE_ENTRYW, 2> table{{{name.data(), run}, {nullptr, nullptr}}};
    return ::StartServiceCtrlDispatcherW(table.data()) != 0 ? 0 : usage();
}
