#include "monitor.hpp"

#include <memory>

#include <aclapi.h>

#include "md/core/log.hpp"

namespace md::win {
namespace {

constexpr DWORD kConnectLimitMs = 10'000;
constexpr DWORD kStepMs = 50;
// Um pouco mais do que o próprio serviço espera pelo driver.
constexpr DWORD kAnswerLimitMs = 30'000;

struct CloseService {
    void operator()(SC_HANDLE handle) const { ::CloseServiceHandle(handle); }
};
using Service = std::unique_ptr<std::remove_pointer_t<SC_HANDLE>, CloseService>;

Service service(DWORD access) {
    const Service manager(::OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT));
    return Service(manager ? ::OpenServiceW(manager.get(), kMonitorService, access) : nullptr);
}

// Qualquer programa pode criar um pipe com o nome do serviço, mas só o Windows pode ser o dono dele.
bool servedByWindows(HANDLE pipe) {
    PSID owner = nullptr;
    PSECURITY_DESCRIPTOR raw = nullptr;
    if (::GetSecurityInfo(pipe, SE_KERNEL_OBJECT, OWNER_SECURITY_INFORMATION, &owner, nullptr,
                          nullptr, nullptr, &raw) != ERROR_SUCCESS) {
        return false;
    }
    const std::unique_ptr<void, decltype(&::LocalFree)> descriptor(raw, ::LocalFree);
    return ::IsWellKnownSid(owner, WinLocalSystemSid) != 0;
}

Handle connect() {
    bool started = false;
    for (DWORD waited = 0; waited < kConnectLimitMs; waited += kStepMs, ::Sleep(kStepMs)) {
        // Quem atende pode saber qual é a conta, mas não agir em nome dela.
        Handle pipe(::CreateFileW(
            kMonitorPipe, kMonitorAccess, 0, nullptr, OPEN_EXISTING,
            FILE_FLAG_OVERLAPPED | SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION, nullptr));
        if (pipe) {
            if (!servedByWindows(pipe.get())) {
                log::error("tela", "outro programa ocupa o lugar do serviço da tela");
                return {};
            }
            DWORD mode = PIPE_READMODE_MESSAGE;
            ::SetNamedPipeHandleState(pipe.get(), &mode, nullptr, nullptr);
            return pipe;
        }
        // Ocupado, basta esperar uma vaga. Sem o pipe, o serviço está parado ou acabou de parar.
        if (::GetLastError() == ERROR_PIPE_BUSY) continue;
        const Service own = service(SERVICE_START);
        if (!own) break;
        started = ::StartServiceW(own.get(), 0, nullptr) != 0 || started;
    }
    log::error("tela", "o serviço da tela {}", started ? "não respondeu" : "não pôde começar");
    return {};
}

} // namespace

std::unique_ptr<VirtualMonitor> VirtualMonitor::open(std::int32_t number) {
    Handle pipe = connect();
    if (!pipe) return nullptr;
    return std::unique_ptr<VirtualMonitor>(new VirtualMonitor(number, std::move(pipe)));
}

MonitorStatus VirtualMonitor::show(Size size) {
    MonitorRequest request{kMonitorVersion, static_cast<std::uint32_t>(number_),
                           static_cast<std::uint32_t>(size.width),
                           static_cast<std::uint32_t>(size.height)};
    const auto ask = [&](MonitorReply& reply) {
        DWORD received = 0;
        return complete(pipe_.get(), nullptr, kAnswerLimitMs, received,
                        [&](OVERLAPPED& operation) {
                            return ::TransactNamedPipe(pipe_.get(), &request, sizeof request,
                                                       &reply, sizeof reply, nullptr, &operation);
                        }) &&
               received == sizeof reply && reply.version == kMonitorVersion;
    };
    MonitorReply reply;
    if (ask(reply)) return reply.status;
    // O serviço pode ter caído, e a tela com ele. Uma conexão nova o começa outra vez.
    pipe_ = connect();
    return pipe_ && ask(reply) ? reply.status : MonitorStatus::Failed;
}

bool monitorServiceInstalled() {
    return service(SERVICE_QUERY_STATUS) != nullptr;
}

} // namespace md::win
