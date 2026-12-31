// TCP sem bloqueio: toda espera termina com os dados, no prazo ou no close() de outra thread. Serve ao
// Linux, ao Android e aos sistemas da Apple.
#include "md/transport/socket.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstring>
#include <utility>

#include <net/if.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <unistd.h>

#include "../address.hpp"
#include "md/core/log.hpp"
#include "md/core/posix/wake.hpp"

namespace md {
namespace {

// Soquete com buffer pequeno: dados parados no kernel não podem mais ser descartados por idade.
constexpr int kSendBuffer = 256 * 1024;
// Sem este teto, o sistema insiste por 15 minutos com quem sumiu da rede sem se despedir.
constexpr int kUnansweredSeconds = 20;

template <class T>
bool setOption(int descriptor, int level, int name, const T& value) {
    return setsockopt(descriptor, level, name, &value, sizeof value) == 0;
}

// Escrever em uma conexão que o outro lado fechou é um erro comum, e não um sinal que derruba o
// programa. Cada família de sistemas pede isso de um jeito.
#ifdef __APPLE__
constexpr int kNoSignal = 0;
constexpr int kStream = SOCK_STREAM;
void configure(int descriptor) {
    setOption(descriptor, SOL_SOCKET, SO_NOSIGPIPE, 1);
    setOption(descriptor, IPPROTO_TCP, TCP_RXT_CONNDROPTIME, kUnansweredSeconds);
#else
constexpr int kNoSignal = MSG_NOSIGNAL;
constexpr int kStream = SOCK_STREAM | SOCK_CLOEXEC;
void configure(int descriptor) {
    setOption(descriptor, IPPROTO_TCP, TCP_USER_TIMEOUT, kUnansweredSeconds * 1000);
#endif
    setOption(descriptor, IPPROTO_TCP, TCP_NODELAY, 1);
    setOption(descriptor, SOL_SOCKET, SO_SNDBUF, kSendBuffer);
}

// Sem isto, um pacote vindo de outra placa alcançaria o endereço autorizado.
bool bindToAdapter(int descriptor, const std::string& adapter) {
#ifdef __APPLE__
    const unsigned index = if_nametoindex(adapter.c_str());
    return index != 0 && setOption(descriptor, IPPROTO_IP, IP_BOUND_IF, index);
#else
    return setsockopt(descriptor, SOL_SOCKET, SO_BINDTODEVICE, adapter.c_str(),
                      static_cast<socklen_t>(adapter.size())) == 0;
#endif
}

int acceptClient(int listener, sockaddr_storage& peer) {
    socklen_t size = sizeof peer;
#ifdef __APPLE__
    return accept(listener, reinterpret_cast<sockaddr*>(&peer), &size);
#else
    return accept4(listener, reinterpret_cast<sockaddr*>(&peer), &size, SOCK_CLOEXEC);
#endif
}

int pollTimeout(std::optional<Micros> deadline) {
    if (!deadline) return -1;
    const Micros left = *deadline - SteadyClock::instance().now();
    // Arredonda para cima: acordar antes do prazo só geraria voltas inúteis.
    return static_cast<int>(std::clamp<Micros::rep>((left.count() + 999) / 1000, 0, 3'600'000));
}

} // namespace

struct SocketChannel::Native {
    explicit Native(int descriptor) : socket(descriptor) {
        makePrivate(socket);
        configure(socket);
    }
    ~Native() { ::close(socket); }
    Native(const Native&) = delete;
    Native& operator=(const Native&) = delete;

    // Falso no prazo ou quando `closed` vira verdadeiro em outra thread.
    [[nodiscard]] bool wait(short events, std::optional<Micros> deadline,
                            const std::atomic<bool>& closed) const {
        std::array<pollfd, 2> set{{{socket, events, 0}, {wake.descriptor(), POLLIN, 0}}};
        while (!closed) {
            const int ready = poll(set.data(), set.size(), pollTimeout(deadline));
            if (ready < 0 && errno == EINTR) continue;
            return ready > 0 && set[0].revents != 0 && !closed;
        }
        return false;
    }

    const int socket;
    const Wake wake;
};

SocketChannel::SocketChannel(NativeSocket socket) : native_(std::make_unique<Native>(socket)) {}
SocketChannel::~SocketChannel() = default;

std::size_t SocketChannel::read(std::span<std::uint8_t> out) {
    while (!closed_) {
        const ssize_t size = recv(native_->socket, out.data(), out.size(), 0);
        if (size > 0) return static_cast<std::size_t>(size);
        if (size == 0 || (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR)) {
            close();
            return 0;
        }
        const Micros::rep deadline = readDeadline_;
        if (!native_->wait(POLLIN, deadline == 0 ? std::nullopt : std::optional(Micros{deadline}),
                           closed_)) {
            return 0;
        }
    }
    return 0;
}

bool SocketChannel::write(BytesView data) {
    while (!data.empty()) {
        if (closed_) return false;
        const ssize_t size = send(native_->socket, data.data(), data.size(), kNoSignal);
        if (size >= 0) {
            data = data.subspan(static_cast<std::size_t>(size));
        } else if (errno == EAGAIN || errno == EWOULDBLOCK) {
            if (!native_->wait(POLLOUT, std::nullopt, closed_)) return false;
        } else if (errno != EINTR) {
            close();
            return false;
        }
    }
    return true;
}

void SocketChannel::setReadDeadline(std::optional<Micros> deadline) {
    readDeadline_ = deadline ? deadline->count() : 0;
}

void SocketChannel::close() {
    if (closed_.exchange(true)) return;
    native_->wake.raise();
    shutdown(native_->socket, SHUT_RDWR);
}

std::string SocketChannel::localAddress() const {
    sockaddr_storage native{};
    socklen_t size = sizeof native;
    if (getsockname(native_->socket, reinterpret_cast<sockaddr*>(&native), &size) != 0) return {};
    return fromNative(native).address;
}

// Com prazo próprio: sem resposta alguma, o do sistema passa de dois minutos.
std::unique_ptr<SocketChannel> SocketChannel::connect(const Endpoint& remote, Micros timeout) {
    sockaddr_storage native{};
    const socklen_t size = toNative(remote, native);
    if (size == 0) return nullptr;
    const int descriptor = socket(native.ss_family, kStream, 0);
    if (descriptor < 0) return nullptr;
    auto channel = std::make_unique<SocketChannel>(descriptor);

    if (::connect(descriptor, reinterpret_cast<const sockaddr*>(&native), size) != 0) {
        int error = errno;
        socklen_t length = sizeof error;
        if (error != EINPROGRESS ||
            !channel->native_->wait(POLLOUT, SteadyClock::instance().now() + timeout,
                                    channel->closed_) ||
            getsockopt(descriptor, SOL_SOCKET, SO_ERROR, &error, &length) != 0 || error != 0) {
            return nullptr;
        }
    }
    return channel;
}

struct TcpListener::Native {
    explicit Native(int descriptor) : socket(descriptor) { makePrivate(socket); }
    ~Native() { ::close(socket); }
    Native(const Native&) = delete;
    Native& operator=(const Native&) = delete;

    const int socket;
    const Wake wake;
};

TcpListener::TcpListener(std::unique_ptr<Native> native, Endpoint endpoint, Handler handler)
    : native_(std::move(native)), endpoint_(std::move(endpoint)), handler_(std::move(handler)),
      thread_([this] { run(); }) {}

TcpListener::~TcpListener() {
    native_->wake.raise();
    thread_.join();
}

std::unique_ptr<TcpListener> TcpListener::open(const Endpoint& local, const std::string& adapter,
                                               Handler handler) {
    sockaddr_storage address{};
    const socklen_t size = toNative(local, address);
    if (size == 0) return nullptr;
    const int descriptor = socket(address.ss_family, kStream, 0);
    if (descriptor < 0) return nullptr;
    auto native = std::make_unique<Native>(descriptor);

    setOption(descriptor, SOL_SOCKET, SO_REUSEADDR, 1);
    sockaddr_storage actual{};
    socklen_t actualSize = sizeof actual;
    if ((!adapter.empty() && !bindToAdapter(descriptor, adapter)) ||
        bind(descriptor, reinterpret_cast<const sockaddr*>(&address), size) != 0 ||
        listen(descriptor, 8) != 0 ||
        getsockname(descriptor, reinterpret_cast<sockaddr*>(&actual), &actualSize) != 0) {
        log::warn("rede", "não foi possível abrir a porta local: {}", std::strerror(errno));
        return nullptr;
    }
    return std::unique_ptr<TcpListener>(
        new TcpListener(std::move(native), fromNative(actual), std::move(handler)));
}

void TcpListener::run() {
    std::array<pollfd, 2> set{
        {{native_->socket, POLLIN, 0}, {native_->wake.descriptor(), POLLIN, 0}}};
    while (true) {
        if (poll(set.data(), set.size(), -1) < 0) continue;
        if (set[1].revents != 0) return;
        sockaddr_storage peer{};
        const int client = acceptClient(native_->socket, peer);
        if (client < 0) {
            // Sem descritores livres, aceitar de novo na hora giraria a CPU à toa.
            if (errno == EMFILE || errno == ENFILE) std::this_thread::sleep_for(Millis{200});
            continue;
        }
        handler_(std::make_unique<SocketChannel>(client), fromNative(peer).address);
    }
}

} // namespace md
