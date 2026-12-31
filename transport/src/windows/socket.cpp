// TCP no Windows: cada operação sobreposta tem o próprio evento, e toda espera termina com os dados, no
// prazo ou no close() de outra thread.
#include "md/transport/socket.hpp"

#include <algorithm>
#include <array>
#include <utility>

#include "../address.hpp"
#include "md/core/log.hpp"

namespace md {
namespace {

// Soquete com buffer pequeno: dados parados no sistema não podem mais ser descartados por idade.
constexpr int kSendBuffer = 256 * 1024;
// Sem este teto, o sistema insiste com quem sumiu da rede sem se despedir.
constexpr int kUnansweredSeconds = 20;

// A biblioteca de rede do Windows precisa ser iniciada uma vez por programa.
void startNetwork() {
    static const int started = [] {
        WSADATA data{};
        return ::WSAStartup(MAKEWORD(2, 2), &data);
    }();
    (void)started;
}

template <class T>
bool setOption(SOCKET socket, int level, int name, const T& value) {
    return ::setsockopt(socket, level, name, reinterpret_cast<const char*>(&value), sizeof value) ==
           0;
}

DWORD waitTime(std::optional<Micros> deadline) {
    if (!deadline) return WSA_INFINITE;
    const Micros left = *deadline - SteadyClock::instance().now();
    // Arredonda para cima: acordar antes do prazo só geraria voltas inúteis.
    return static_cast<DWORD>(std::clamp<Micros::rep>((left.count() + 999) / 1000, 0, 3'600'000));
}

class Event {
  public:
    Event() : handle_(::WSACreateEvent()) {}
    ~Event() { ::WSACloseEvent(handle_); }
    Event(const Event&) = delete;
    Event& operator=(const Event&) = delete;
    [[nodiscard]] WSAEVENT get() const { return handle_; }

  private:
    WSAEVENT handle_;
};

// Soquete com posse única. Um programa filho não o herda.
class Socket {
  public:
    explicit Socket(SOCKET handle) : handle_(handle) {}
    explicit Socket(int family)
        : handle_(::WSASocketW(family, SOCK_STREAM, IPPROTO_TCP, nullptr, 0,
                               WSA_FLAG_OVERLAPPED | WSA_FLAG_NO_HANDLE_INHERIT)) {}
    ~Socket() {
        if (valid()) ::closesocket(handle_);
    }
    Socket(const Socket&) = delete;
    Socket& operator=(const Socket&) = delete;
    [[nodiscard]] SOCKET get() const { return handle_; }
    [[nodiscard]] bool valid() const { return handle_ != INVALID_SOCKET; }
    SOCKET release() { return std::exchange(handle_, INVALID_SOCKET); }

  private:
    SOCKET handle_;
};

// Avisar por evento põe o soquete em modo sem bloqueio, que as operações sobrepostas dispensam.
void stopNotifying(SOCKET socket) {
    ::WSAEventSelect(socket, nullptr, 0);
    u_long blocking = 0;
    ::ioctlsocket(socket, FIONBIO, &blocking);
}

} // namespace

struct SocketChannel::Native {
    explicit Native(SOCKET handle) : socket(handle) {
        ::SetHandleInformation(reinterpret_cast<HANDLE>(handle), HANDLE_FLAG_INHERIT, 0);
        setOption(handle, IPPROTO_TCP, TCP_NODELAY, 1);
        setOption(handle, SOL_SOCKET, SO_SNDBUF, kSendBuffer);
        setOption(handle, IPPROTO_TCP, TCP_MAXRT, kUnansweredSeconds);
    }

    enum class Outcome { Done, Failed, Expired };

    // Completa uma operação já pedida ao sistema, que escreve em `operation` até o fim: em nenhum caso
    // este método volta antes disso.
    Outcome finish(int started, WSAOVERLAPPED& operation, std::optional<Micros> deadline,
                   const std::atomic<bool>& closed, DWORD& transferred) const {
        DWORD flags = 0;
        if (started != 0 && ::WSAGetLastError() != WSA_IO_PENDING) return Outcome::Failed;
        const std::array<WSAEVENT, 2> events{operation.hEvent, wake.get()};
        const DWORD result = ::WSAWaitForMultipleEvents(events.size(), events.data(), FALSE,
                                                        waitTime(deadline), FALSE);
        const bool ready = result == WSA_WAIT_EVENT_0;
        if (!ready) ::CancelIoEx(reinterpret_cast<HANDLE>(socket.get()), &operation);
        // Os dados podem ter chegado junto com o prazo, e não se perdem.
        const bool complete =
            ::WSAGetOverlappedResult(socket.get(), &operation, &transferred, TRUE, &flags) != 0;
        if (complete) return Outcome::Done;
        return ready || closed ? Outcome::Failed : Outcome::Expired;
    }

    const Socket socket;
    const Event wake;
    const Event readable;
    const Event writable;
};

SocketChannel::SocketChannel(NativeSocket socket) : native_(std::make_unique<Native>(socket)) {}
SocketChannel::~SocketChannel() = default;

std::size_t SocketChannel::read(std::span<std::uint8_t> out) {
    if (closed_) return 0;
    WSABUF buffer{static_cast<ULONG>(out.size()), reinterpret_cast<char*>(out.data())};
    WSAOVERLAPPED operation{};
    operation.hEvent = native_->readable.get();
    ::WSAResetEvent(operation.hEvent);
    DWORD flags = 0;
    DWORD size = 0;
    const int started =
        ::WSARecv(native_->socket.get(), &buffer, 1, nullptr, &flags, &operation, nullptr);
    const Micros::rep deadline = readDeadline_;
    const auto outcome = native_->finish(
        started, operation, deadline == 0 ? std::nullopt : std::optional(Micros{deadline}), closed_,
        size);
    if (outcome == Native::Outcome::Expired) return 0;
    if (outcome == Native::Outcome::Failed || size == 0) {
        close();
        return 0;
    }
    return size;
}

bool SocketChannel::write(BytesView data) {
    while (!data.empty()) {
        if (closed_) return false;
        // O sistema só lê daqui, mas a estrutura dele serve também para receber.
        WSABUF buffer{static_cast<ULONG>(data.size()),
                      const_cast<char*>(reinterpret_cast<const char*>(data.data()))};
        WSAOVERLAPPED operation{};
        operation.hEvent = native_->writable.get();
        ::WSAResetEvent(operation.hEvent);
        DWORD size = 0;
        const int started =
            ::WSASend(native_->socket.get(), &buffer, 1, nullptr, 0, &operation, nullptr);
        if (native_->finish(started, operation, std::nullopt, closed_, size) !=
            Native::Outcome::Done) {
            close();
            return false;
        }
        data = data.subspan(size);
    }
    return true;
}

void SocketChannel::setReadDeadline(std::optional<Micros> deadline) {
    readDeadline_ = deadline ? deadline->count() : 0;
}

void SocketChannel::close() {
    if (closed_.exchange(true)) return;
    ::WSASetEvent(native_->wake.get());
    ::shutdown(native_->socket.get(), SD_BOTH);
}

std::string SocketChannel::localAddress() const {
    sockaddr_storage address{};
    int size = sizeof address;
    if (::getsockname(native_->socket.get(), reinterpret_cast<sockaddr*>(&address), &size) != 0) {
        return {};
    }
    return fromNative(address).address;
}

// Com prazo próprio: sem resposta alguma, o do sistema passa de vinte segundos.
std::unique_ptr<SocketChannel> SocketChannel::connect(const Endpoint& remote, Micros timeout) {
    startNetwork();
    sockaddr_storage address{};
    const socklen_t size = toNative(remote, address);
    if (size == 0) return nullptr;
    Socket socket(static_cast<int>(address.ss_family));
    if (!socket.valid()) return nullptr;
    const Event connected;
    if (::WSAEventSelect(socket.get(), connected.get(), FD_CONNECT) != 0) return nullptr;
    if (::connect(socket.get(), reinterpret_cast<const sockaddr*>(&address), size) != 0) {
        if (::WSAGetLastError() != WSAEWOULDBLOCK) return nullptr;
        const WSAEVENT event = connected.get();
        const DWORD limit = waitTime(SteadyClock::instance().now() + timeout);
        WSANETWORKEVENTS events{};
        if (::WSAWaitForMultipleEvents(1, &event, FALSE, limit, FALSE) != WSA_WAIT_EVENT_0 ||
            ::WSAEnumNetworkEvents(socket.get(), event, &events) != 0 ||
            events.iErrorCode[FD_CONNECT_BIT] != 0) {
            return nullptr;
        }
    }
    stopNotifying(socket.get());
    return std::make_unique<SocketChannel>(socket.release());
}

struct TcpListener::Native {
    explicit Native(int family) : socket(family) {}
    const Socket socket;
    const Event arrived;
    const Event wake;
};

TcpListener::TcpListener(std::unique_ptr<Native> native, Endpoint endpoint, Handler handler)
    : native_(std::move(native)), endpoint_(std::move(endpoint)), handler_(std::move(handler)),
      thread_([this] { run(); }) {}

TcpListener::~TcpListener() {
    ::WSASetEvent(native_->wake.get());
    thread_.join();
}

// O Windows já descarta o que chega por uma placa para o endereço de outra, então basta escutar no
// endereço da placa escolhida.
std::unique_ptr<TcpListener> TcpListener::open(const Endpoint& local,
                                               const std::string& /*adapter*/, Handler handler) {
    startNetwork();
    sockaddr_storage address{};
    const socklen_t size = toNative(local, address);
    if (size == 0) return nullptr;
    auto native = std::make_unique<Native>(static_cast<int>(address.ss_family));
    const SOCKET socket = native->socket.get();
    if (!native->socket.valid()) return nullptr;

    // Impede outro programa de tomar a mesma porta, o que aqui seria permitido por padrão.
    setOption(socket, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, 1);
    sockaddr_storage actual{};
    int actualSize = sizeof actual;
    if (::bind(socket, reinterpret_cast<const sockaddr*>(&address), size) != 0 ||
        ::listen(socket, 8) != 0 ||
        ::getsockname(socket, reinterpret_cast<sockaddr*>(&actual), &actualSize) != 0 ||
        ::WSAEventSelect(socket, native->arrived.get(), FD_ACCEPT) != 0) {
        log::warn("rede", "não foi possível abrir a porta local (código {})", ::WSAGetLastError());
        return nullptr;
    }
    return std::unique_ptr<TcpListener>(
        new TcpListener(std::move(native), fromNative(actual), std::move(handler)));
}

void TcpListener::run() {
    const std::array<WSAEVENT, 2> events{native_->wake.get(), native_->arrived.get()};
    while (true) {
        const DWORD ready =
            ::WSAWaitForMultipleEvents(events.size(), events.data(), FALSE, WSA_INFINITE, FALSE);
        if (ready == WSA_WAIT_EVENT_0) return;
        WSANETWORKEVENTS news{};
        ::WSAEnumNetworkEvents(native_->socket.get(), native_->arrived.get(), &news);
        sockaddr_storage peer{};
        int size = sizeof peer;
        // Um aviso só pode anunciar várias conexões, mas aceitar uma faz o sistema avisar de novo se
        // houver outra.
        const SOCKET client =
            ::accept(native_->socket.get(), reinterpret_cast<sockaddr*>(&peer), &size);
        if (client == INVALID_SOCKET) {
            // Sem recursos livres, aceitar de novo na hora giraria a CPU à toa.
            if (::WSAGetLastError() != WSAEWOULDBLOCK) std::this_thread::sleep_for(Millis{200});
            continue;
        }
        stopNotifying(client);
        handler_(std::make_unique<SocketChannel>(client), fromNative(peer).address);
    }
}

} // namespace md
