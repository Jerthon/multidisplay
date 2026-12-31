#include "md/windows/win32.hpp"

#include <memory>
#include <vector>

#include <sddl.h>

namespace md::win {

std::wstring wide(std::string_view utf8) {
    const int size = static_cast<int>(utf8.size());
    std::wstring text(
        static_cast<std::size_t>(::MultiByteToWideChar(CP_UTF8, 0, utf8.data(), size, nullptr, 0)),
        L'\0');
    ::MultiByteToWideChar(CP_UTF8, 0, utf8.data(), size, text.data(),
                          static_cast<int>(text.size()));
    return text;
}

std::string narrow(std::wstring_view text) {
    const int size = static_cast<int>(text.size());
    std::string utf8(static_cast<std::size_t>(::WideCharToMultiByte(CP_UTF8, 0, text.data(), size,
                                                                    nullptr, 0, nullptr, nullptr)),
                     '\0');
    ::WideCharToMultiByte(CP_UTF8, 0, text.data(), size, utf8.data(), static_cast<int>(utf8.size()),
                          nullptr, nullptr);
    return utf8;
}

std::wstring monitorName(const std::wstring& device) {
    DISPLAY_DEVICEW monitor{};
    monitor.cb = sizeof monitor;
    return ::EnumDisplayDevicesW(device.c_str(), 0, &monitor, EDD_GET_DEVICE_INTERFACE_NAME) != 0
               ? monitor.DeviceID
               : device;
}

std::wstring accountOf(HANDLE process) {
    HANDLE raw = nullptr;
    if (::OpenProcessToken(process, TOKEN_QUERY, &raw) == 0) return {};
    const Handle token(raw);
    DWORD size = 0;
    ::GetTokenInformation(token.get(), TokenUser, nullptr, 0, &size);
    std::vector<BYTE> buffer(size);
    if (::GetTokenInformation(token.get(), TokenUser, buffer.data(), size, &size) == 0) return {};
    wchar_t* text = nullptr;
    if (::ConvertSidToStringSidW(reinterpret_cast<const TOKEN_USER*>(buffer.data())->User.Sid,
                                 &text) == 0) {
        return {};
    }
    const std::unique_ptr<wchar_t, decltype(&::LocalFree)> owner(text, ::LocalFree);
    return text;
}

std::wstring currentAccount() {
    return accountOf(::GetCurrentProcess());
}

Permissions::Permissions(const std::wstring& sddl) {
    ::ConvertStringSecurityDescriptorToSecurityDescriptorW(
        sddl.c_str(), SDDL_REVISION_1, &attributes_.lpSecurityDescriptor, nullptr);
}

Permissions::~Permissions() {
    ::LocalFree(attributes_.lpSecurityDescriptor);
}

} // namespace md::win
