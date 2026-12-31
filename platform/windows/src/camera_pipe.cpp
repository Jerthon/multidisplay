#include "md/windows/camera_pipe.hpp"

#include <algorithm>
#include <utility>

namespace md::win {
namespace {

constexpr std::wstring_view kPrefix = LR"(\\.\pipe\MultiDisplay.)";
constexpr DWORD kRetryMs = 500;
// Mesmo com a câmera fechada, o agente repete a imagem a cada segundo.
constexpr DWORD kSilenceMs = 5'000;

} // namespace

std::wstring cameraPipe(const std::wstring& account, std::int32_t number) {
    return std::wstring(kPrefix) + account + L".camera." + std::to_wstring(number);
}

bool isCameraPipe(std::wstring_view name) {
    if (!name.starts_with(kPrefix)) return false;
    name.remove_prefix(kPrefix.size());
    return !name.empty() && std::ranges::all_of(name, [](wchar_t c) {
        return (c >= L'0' && c <= L'9') || (c >= L'A' && c <= L'Z') || (c >= L'a' && c <= L'z') ||
               c == L'-' || c == L'.';
    });
}

CameraReader::CameraReader(std::wstring pipe, Frame frame)
    : name_(std::move(pipe)), frame_(std::move(frame)), thread_([this] { run(); }) {}

CameraReader::~CameraReader() {
    ::SetEvent(stop_.get());
    thread_.join();
}

void CameraReader::run() {
    Bytes frame(kCameraFrame);
    do {
        // Quem ocupasse este nome no lugar do agente ganharia, sem as opções de segurança, o direito de
        // agir com a conta de quem se conectou.
        const Handle pipe(::CreateFileW(
            name_.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING,
            FILE_FLAG_OVERLAPPED | SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION, nullptr));
        while (pipe && read(pipe.get(), frame)) frame_(frame);
    } while (::WaitForSingleObject(stop_.get(), kRetryMs) == WAIT_TIMEOUT);
}

bool CameraReader::read(HANDLE pipe, Bytes& frame) const {
    std::size_t filled = 0;
    while (filled < frame.size()) {
        DWORD size = 0;
        const bool received =
            complete(pipe, stop_.get(), kSilenceMs, size, [&](OVERLAPPED& operation) {
                return ::ReadFile(pipe, frame.data() + filled,
                                  static_cast<DWORD>(frame.size() - filled), nullptr, &operation);
            });
        if (!received || size == 0) return false;
        filled += size;
    }
    return true;
}

} // namespace md::win
