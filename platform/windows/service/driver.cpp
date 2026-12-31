#include "driver.hpp"

#include <array>
#include <cstdint>
#include <string>

#include <windows.h>
#include <setupapi.h>

#include "md/windows/monitor_pipe.hpp"
#include "monitors.hpp"

namespace md::win::driver {
namespace {

// O nome que o Windows deu ao driver ("oem12.inf"), guardado só quando foi o MultiDisplay que o trouxe.
constexpr const wchar_t* kKey = LR"(SOFTWARE\MultiDisplay)";
constexpr const wchar_t* kName = L"Driver";

// Cada tela que já existiu continua anotada no Windows e prenderia o driver.
void removeMonitors() {
    const HDEVINFO devices = ::SetupDiCreateDeviceInfoList(nullptr, nullptr);
    if (devices == INVALID_HANDLE_VALUE) return;
    for (std::uint32_t number = 1; number <= kLastMonitor; ++number) {
        SP_DEVINFO_DATA device{};
        device.cbSize = sizeof device;
        if (::SetupDiOpenDeviceInfoW(devices, Monitors::instance(number).c_str(), nullptr, 0,
                                     &device) != 0) {
            ::SetupDiCallClassInstaller(DIF_REMOVE, devices, &device);
        }
    }
    ::SetupDiDestroyDeviceInfoList(devices);
}

} // namespace

bool add(const std::filesystem::path& file) {
    std::array<wchar_t, MAX_PATH> copy{};
    wchar_t* name = nullptr;
    if (::SetupCopyOEMInfW(file.c_str(), nullptr, SPOST_PATH, SP_COPY_NOOVERWRITE, copy.data(),
                           static_cast<DWORD>(copy.size()), nullptr, &name) == 0) {
        return ::GetLastError() == ERROR_FILE_EXISTS;
    }
    const std::wstring installed = name;
    ::RegSetKeyValueW(HKEY_LOCAL_MACHINE, kKey, kName, REG_SZ, installed.c_str(),
                      static_cast<DWORD>((installed.size() + 1) * sizeof(wchar_t)));
    return true;
}

bool remove() {
    removeMonitors();
    std::array<wchar_t, MAX_PATH> name{};
    DWORD size = sizeof name;
    if (::RegGetValueW(HKEY_LOCAL_MACHINE, kKey, kName, RRF_RT_REG_SZ, nullptr, name.data(),
                       &size) != ERROR_SUCCESS) {
        return true;
    }
    if (::SetupUninstallOEMInfW(name.data(), SUOI_FORCEDELETE, nullptr) == 0) return false;
    ::RegDeleteTreeW(HKEY_LOCAL_MACHINE, kKey);
    return true;
}

} // namespace md::win::driver
