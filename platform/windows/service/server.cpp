#include "server.hpp"

#include <utility>

namespace md::win {
namespace {

// A pessoa diante do computador só pode usar o pipe. O dono declarado é o próprio Windows, o que nenhum
// programa comum consegue imitar, e é por ele que o agente reconhece o serviço.
constexpr const wchar_t* kPermissions = L"O:SYD:P(A;;GA;;;SY)(A;;0x12018b;;;IU)";
static_assert(kMonitorAccess == 0x12018B);
constexpr DWORD kMaxClients = 16;
constexpr DWORD kIdleMs = 10'000;
constexpr DWORD kBufferSize = 64;

template <class Message>
bool receive(HANDLE pipe, HANDLE stop, Message& message) {
    DWORD size = 0;
    // Uma mensagem maior do que a esperada também conta como erro.
    return complete(pipe, stop, INFINITE, size,
                    [&](OVERLAPPED& operation) {
                        return ::ReadFile(pipe, &message, sizeof message, nullptr, &operation);
                    }) &&
           size == sizeof message;
}

template <class Message>
bool send(HANDLE pipe, HANDLE stop, const Message& message) {
    DWORD size = 0;
    return complete(pipe, stop, INFINITE, size, [&](OVERLAPPED& operation) {
        return ::WriteFile(pipe, &message, sizeof message, nullptr, &operation);
    });
}

bool acceptable(std::uint32_t side) {
    return side >= kShortestSide && side <= kLongestSide && side % 2 == 0;
}

} // namespace

Server::Server(Screens screens, HANDLE stop)
    : screens_(std::move(screens)), stop_(stop),
      pipe_({kMonitorPipe, kPermissions, PIPE_ACCESS_DUPLEX,
             PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE, kMaxClients, kBufferSize},
            stop, [this](HANDLE pipe) { attend(pipe); }) {}

void Server::run() {
    if (pipe_.open()) pipe_.run(kIdleMs);
}

void Server::attend(HANDLE pipe) {
    std::uint32_t owned = 0;
    MonitorRequest request;
    while (receive(pipe, stop_, request)) {
        if (!send(pipe, stop_, MonitorReply{kMonitorVersion, handle(request, owned)})) break;
    }
    if (owned == 0) return;
    screens_.remove(owned);
    const std::lock_guard lock(mutex_);
    taken_[owned] = false;
}

MonitorStatus Server::handle(const MonitorRequest& request, std::uint32_t& owned) {
    if (request.version != kMonitorVersion || request.number == 0 ||
        request.number > kLastMonitor || (owned != 0 && owned != request.number) ||
        !acceptable(request.width) || !acceptable(request.height)) {
        return MonitorStatus::Invalid;
    }
    if (owned == 0) {
        const std::lock_guard lock(mutex_);
        if (std::exchange(taken_[request.number], true)) return MonitorStatus::Taken;
        owned = request.number;
    }
    return screens_.show(owned, {static_cast<std::int32_t>(request.width),
                                 static_cast<std::int32_t>(request.height)});
}

} // namespace md::win
