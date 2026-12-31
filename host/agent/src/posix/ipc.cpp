// Canal local em um soquete Unix, dentro de uma pasta que só a própria conta consegue abrir.
#include "md/agent/ipc.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>

#include <fcntl.h>
#include <poll.h>
#include <sys/file.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

#include "md/core/log.hpp"
#include "md/core/posix/wake.hpp"

namespace md::ipc {
namespace {

constexpr std::size_t kMaxClients = 8;
// Uma interface que parou de ler é desligada, em vez de acumular estados na memória do agente.
constexpr std::size_t kMaxPending = std::size_t{1024} * 1024;

// Pasta temporária da sessão que o sistema já entrega fechada às outras contas.
std::string privateRoot() {
#ifdef __APPLE__
    std::array<char, 1024> path{};
    const std::size_t size = ::confstr(_CS_DARWIN_USER_TEMP_DIR, path.data(), path.size());
    return size > 1 && size <= path.size() ? std::string(path.data()) : std::string{};
#else
    const char* root = std::getenv("XDG_RUNTIME_DIR");
    return root != nullptr && *root == '/' ? std::string(root) + "/" : std::string{};
#endif
}

std::string directory() {
    const std::string root = privateRoot();
    return root.empty() ? root : root + "multidisplay/";
}

std::string addressOf(const char* file) {
    const std::string folder = directory();
    return folder.empty() ? folder : folder + file;
}

bool toNative(const std::string& path, sockaddr_un& address) {
    address = {};
    address.sun_family = AF_UNIX;
    if (path.empty() || path.size() >= sizeof(address.sun_path)) return false;
    std::memcpy(address.sun_path, path.data(), path.size());
    return true;
}

// Escrever para quem já saiu é um erro comum, e não um sinal que derruba o programa. Cada família de
// sistemas pede isso de um jeito.
#ifdef __APPLE__
constexpr int kNoSignal = 0;
void silence(int socket) {
    const int on = 1;
    ::setsockopt(socket, SOL_SOCKET, SO_NOSIGPIPE, &on, sizeof(on));
}
#else
constexpr int kNoSignal = MSG_NOSIGNAL;
void silence(int /*socket*/) {}
#endif

int openSocket() {
    const int socket = ::socket(AF_UNIX, SOCK_STREAM, 0);
    if (socket < 0) return socket;
    ::fcntl(socket, F_SETFD, FD_CLOEXEC);
    silence(socket);
    return socket;
}

// As permissões da pasta já bastariam; isto protege caso ela seja alterada.
bool sameAccount(int socket) {
#ifdef __APPLE__
    uid_t user = 0;
    gid_t group = 0;
    return ::getpeereid(socket, &user, &group) == 0 && user == ::geteuid();
#else
    ucred peer{};
    socklen_t size = sizeof(peer);
    return ::getsockopt(socket, SOL_SOCKET, SO_PEERCRED, &peer, &size) == 0 &&
           peer.uid == ::geteuid();
#endif
}

} // namespace

std::string agentAddress() {
    return addressOf("agent.sock");
}

std::string interfaceAddress() {
    return addressOf("interface.sock");
}

bool prepareAddresses() {
    const std::string path = directory();
    if (path.empty()) return false;
    ::mkdir(path.c_str(), 0700);
    // Sem a barra do fim, que faria o sistema seguir um link simbólico plantado por outro programa.
    const std::string folder = path.substr(0, path.size() - 1);
    struct stat info{};
    return ::lstat(folder.c_str(), &info) == 0 && S_ISDIR(info.st_mode) &&
           info.st_uid == ::geteuid() && (info.st_mode & 0077) == 0;
}

bool servedByThisAccount(std::intptr_t connection) {
    return sameAccount(static_cast<int>(connection));
}

struct Server::Impl {
    // Uma interface conectada, com o que falta entender e o que falta mandar a ela.
    struct Connection {
        ClientId id = 0;
        int socket = -1;
        bool subscribed = false;
        bool indicator = false;
        bool dead = false;
        std::string input;
        std::string output;
    };

    Impl(int listening, int held, Handler callback)
        : listener(listening), lock(held), handler(std::move(callback)) {
        makePrivate(listener);
        thread = std::thread([this] { run(); });
    }
    ~Impl();
    void run();
    void acceptClient();
    void receive(Connection& client, std::vector<std::string>& messages);
    static void flush(Connection& client);
    static void queue(Connection& client, std::string_view message);
    Connection* find(ClientId id) {
        const auto found = std::ranges::find(clients, id, &Connection::id);
        return found == clients.end() ? nullptr : &*found;
    }

    const int listener;
    const int lock; // mantido aberto: garante um só agente por sessão
    const Wake wake;
    const Handler handler;
    std::mutex mutex;
    std::deque<Connection> clients;
    ClientId nextId = 1;
    bool stopping = false;
    std::thread thread;
};

std::unique_ptr<Server> Server::open(Handler handler) {
    if (!prepareAddresses()) {
        log::error("agente", "diretório de execução indisponível ou inseguro");
        return nullptr;
    }
    const int lock = ::open(addressOf("agent.lock").c_str(), O_CREAT | O_RDWR | O_CLOEXEC, 0600);
    if (lock < 0 || ::flock(lock, LOCK_EX | LOCK_NB) != 0) {
        if (lock >= 0) ::close(lock);
        log::error("agente", "já existe um agente em execução nesta sessão");
        return nullptr;
    }
    const std::string path = agentAddress();
    ::unlink(path.c_str()); // sobra de um agente que caiu; a trava garante que não há outro
    sockaddr_un address{};
    const int listener = openSocket();
    const mode_t previous = ::umask(0177);
    const bool bound =
        listener >= 0 && toNative(path, address) &&
        ::bind(listener, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) == 0 &&
        ::listen(listener, 4) == 0;
    ::umask(previous);
    if (!bound) {
        ::close(listener);
        ::close(lock);
        log::error("agente", "não foi possível abrir o canal local");
        return nullptr;
    }
    return std::unique_ptr<Server>(
        new Server(std::make_unique<Impl>(listener, lock, std::move(handler))));
}

Server::Server(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
Server::~Server() = default;

Server::Impl::~Impl() {
    {
        const std::lock_guard guard(mutex);
        stopping = true;
    }
    wake.raise();
    thread.join();
    for (const Connection& client : clients) ::close(client.socket);
    ::unlink(agentAddress().c_str());
    ::close(listener);
    ::close(lock);
}

void Server::Impl::queue(Connection& client, std::string_view message) {
    if (client.dead) return;
    if (client.output.size() + message.size() > kMaxPending) {
        client.dead = true;
        return;
    }
    client.output += frame(message);
}

void Server::send(ClientId id, std::string_view message) {
    {
        const std::lock_guard guard(impl_->mutex);
        Impl::Connection* client = impl_->find(id);
        if (client == nullptr) return;
        Impl::queue(*client, message);
    }
    impl_->wake.raise();
}

void Server::subscribe(ClientId id, bool indicator) {
    const std::lock_guard guard(impl_->mutex);
    Impl::Connection* client = impl_->find(id);
    if (client == nullptr) return;
    client->subscribed = true;
    client->indicator = indicator;
}

bool Server::hasSubscribers() {
    const std::lock_guard guard(impl_->mutex);
    return std::ranges::any_of(impl_->clients, &Impl::Connection::subscribed);
}

bool Server::hasIndicator() {
    const std::lock_guard guard(impl_->mutex);
    return std::ranges::any_of(impl_->clients, &Impl::Connection::indicator);
}

void Server::broadcast(std::string_view message) {
    {
        const std::lock_guard guard(impl_->mutex);
        for (Impl::Connection& client : impl_->clients) {
            if (client.subscribed) Impl::queue(client, message);
        }
    }
    impl_->wake.raise();
}

void Server::Impl::acceptClient() {
    const int socket = ::accept(listener, nullptr, nullptr);
    if (socket < 0) return;
    makePrivate(socket);
    silence(socket);
    if (!sameAccount(socket) || clients.size() >= kMaxClients) {
        ::close(socket);
        return;
    }
    Connection client;
    client.id = nextId++;
    client.socket = socket;
    clients.push_back(std::move(client));
}

void Server::Impl::receive(Connection& client, std::vector<std::string>& messages) {
    std::array<char, 8192> chunk{};
    // O soquete não bloqueia, então a trava de quem chama não fica presa.
    // NOLINTNEXTLINE(clang-analyzer-unix.BlockInCriticalSection)
    const ssize_t size = ::recv(client.socket, chunk.data(), chunk.size(), 0);
    if (size == 0 || (size < 0 && errno != EAGAIN && errno != EINTR)) {
        client.dead = true;
        return;
    }
    if (size > 0) client.input.append(chunk.data(), static_cast<std::size_t>(size));
    bool valid = true;
    while (auto message = unframe(client.input, valid)) messages.push_back(std::move(*message));
    client.dead = client.dead || !valid;
}

void Server::Impl::flush(Connection& client) {
    const ssize_t sent =
        ::send(client.socket, client.output.data(), client.output.size(), kNoSignal);
    if (sent > 0) {
        client.output.erase(0, static_cast<std::size_t>(sent));
    } else if (sent < 0 && errno != EAGAIN && errno != EINTR) {
        client.dead = true;
    }
}

void Server::Impl::run() {
    std::vector<pollfd> set;
    std::vector<std::pair<ClientId, std::string>> ready;
    while (true) {
        set.assign({{wake.descriptor(), POLLIN, 0}, {listener, POLLIN, 0}});
        {
            const std::lock_guard guard(mutex);
            if (stopping) return;
            std::erase_if(clients, [](const Connection& client) {
                if (client.dead) ::close(client.socket);
                return client.dead;
            });
            for (const Connection& client : clients) {
                const int events = POLLIN | (client.output.empty() ? 0 : POLLOUT);
                set.push_back({client.socket, static_cast<short>(events), 0});
            }
        }
        ::poll(set.data(), static_cast<nfds_t>(set.size()), -1);
        wake.clear();
        ready.clear();
        {
            const std::lock_guard guard(mutex);
            for (std::size_t i = 2; i < set.size(); ++i) {
                Connection& client = clients[i - 2]; // só esta thread altera a lista
                std::vector<std::string> messages;
                if ((set[i].revents & (POLLIN | POLLHUP | POLLERR)) != 0) receive(client, messages);
                if ((set[i].revents & POLLOUT) != 0 && !client.dead) flush(client);
                for (std::string& message : messages)
                    ready.emplace_back(client.id, std::move(message));
            }
            if ((set[1].revents & POLLIN) != 0) acceptClient();
        }
        // Sem a trava: quem trata o pedido responde por send(), que também a usa.
        for (auto& [id, message] : ready) handler(id, std::move(message));
    }
}

// ---- Linha de comando ----

struct Client::Impl {
    explicit Impl(int connected) : socket(connected) {}
    ~Impl() { ::close(socket); }
    Impl(const Impl&) = delete;
    Impl& operator=(const Impl&) = delete;

    const int socket;
    std::string buffer;
};

Client::Client(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
Client::~Client() = default;

std::unique_ptr<Client> Client::connect() {
    sockaddr_un address{};
    if (!toNative(agentAddress(), address)) return nullptr;
    const int socket = openSocket();
    if (socket < 0) return nullptr;
    auto impl = std::make_unique<Impl>(socket);
    if (::connect(socket, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) != 0) {
        return nullptr;
    }
    return std::unique_ptr<Client>(new Client(std::move(impl)));
}

bool Client::send(std::string_view message) {
    const std::string data = frame(message);
    std::size_t sent = 0;
    while (sent < data.size()) {
        const ssize_t size =
            ::send(impl_->socket, data.data() + sent, data.size() - sent, kNoSignal);
        if (size <= 0) return false;
        sent += static_cast<std::size_t>(size);
    }
    return true;
}

std::optional<std::string> Client::receive() {
    std::array<char, 8192> chunk{};
    bool valid = true;
    while (true) {
        if (auto message = unframe(impl_->buffer, valid)) return message;
        const ssize_t size = valid ? ::recv(impl_->socket, chunk.data(), chunk.size(), 0) : 0;
        if (size <= 0) return std::nullopt;
        impl_->buffer.append(chunk.data(), static_cast<std::size_t>(size));
    }
}

} // namespace md::ipc
