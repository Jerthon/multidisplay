// Canal local no Windows: um pipe nomeado que só a própria conta consegue abrir. Uma thread cuida de
// todas as interfaces por uma porta de conclusão.
#include "md/agent/ipc.hpp"

#include <algorithm>
#include <array>
#include <list>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>

#include "md/core/log.hpp"
#include "md/windows/win32.hpp"

namespace md::ipc {
namespace {

using win::Handle;

constexpr std::size_t kMaxClients = 8;
// Uma interface que parou de ler é desligada, em vez de acumular estados na memória do agente.
constexpr std::size_t kMaxPending = std::size_t{1024} * 1024;
constexpr DWORD kPipeBuffer = 64 * 1024;
constexpr DWORD kBusyPatienceMs = 2'000;

// O nome leva a conta: os pipes de todas as pessoas do computador ficam no mesmo lugar.
std::string addressOf(const char* channel) {
    const std::wstring account = win::currentAccount();
    if (account.empty()) return {};
    return "\\\\.\\pipe\\MultiDisplay." + win::narrow(account) + "." + channel;
}

} // namespace

std::string agentAddress() {
    return addressOf("agente");
}

std::string interfaceAddress() {
    return addressOf("interface");
}

bool prepareAddresses() {
    return !win::currentAccount().empty();
}

// Outra conta poderia criar antes um pipe com este nome e se passar pelo agente.
bool servedByThisAccount(std::intptr_t connection) {
    ULONG process = 0;
    if (::GetNamedPipeServerProcessId(reinterpret_cast<HANDLE>(connection), &process) == 0) {
        return false;
    }
    const Handle server(::OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, process));
    return server && win::accountOf(server.get()) == win::currentAccount();
}

struct Server::Impl {
    // Uma instância do pipe: à espera de alguém ou já com uma interface.
    struct Connection {
        explicit Connection(HANDLE handle) : pipe(handle) {}
        Handle pipe;
        ClientId id = 0; // zero enquanto ninguém chegou
        bool subscribed = false;
        bool indicator = false;
        bool dead = false;
        int pending = 0; // operações que o sistema ainda não devolveu, e que usam este objeto
        OVERLAPPED reading{};
        OVERLAPPED writing{};
        std::array<char, 8192> chunk{};
        std::string input;
        std::string output;
        std::string sending; // o que o sistema está lendo agora
    };

    explicit Impl(Handler callback)
        : handler(std::move(callback)), permissions(L"D:P(A;;GA;;;" + win::currentAccount() + L")"),
          port(::CreateIoCompletionPort(INVALID_HANDLE_VALUE, nullptr, 0, 1)) {}

    [[nodiscard]] bool listen(bool first);
    void run();
    void wake() const { ::PostQueuedCompletionStatus(port.get(), 0, 0, nullptr); }
    void queue(Connection& client, std::string_view message) const;
    void read(Connection& client) const;
    void flush(Connection& client) const;
    static void drop(Connection& client);
    void completed(Connection& client, const OVERLAPPED* operation, bool done, DWORD size,
                   std::vector<std::pair<ClientId, std::string>>& ready);
    Connection* find(ClientId id) {
        const auto found = std::ranges::find(connections, id, &Connection::id);
        return found == connections.end() ? nullptr : &*found;
    }

    const Handler handler;
    win::Permissions permissions;
    const Handle port;
    std::mutex mutex;
    std::list<Connection> connections; // uma lista: o sistema guarda o endereço de cada uma
    ClientId nextId = 1;
    bool stopping = false;
    std::thread thread;
};

// Deixa uma instância à espera da próxima interface.
bool Server::Impl::listen(bool first) {
    const DWORD mode =
        PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED | (first ? FILE_FLAG_FIRST_PIPE_INSTANCE : 0);
    HANDLE pipe = ::CreateNamedPipeW(
        win::wide(agentAddress()).c_str(), mode,
        PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS,
        PIPE_UNLIMITED_INSTANCES, kPipeBuffer, kPipeBuffer, 0, permissions.get());
    if (pipe == INVALID_HANDLE_VALUE) return false;
    Connection& waiting = connections.emplace_back(pipe);
    ::CreateIoCompletionPort(pipe, port.get(), reinterpret_cast<ULONG_PTR>(&waiting), 0);
    ++waiting.pending;
    if (::ConnectNamedPipe(pipe, &waiting.reading) == 0 &&
        ::GetLastError() == ERROR_PIPE_CONNECTED) {
        // Alguém chegou entre a criação e a espera, e disso o sistema não avisa.
        ::PostQueuedCompletionStatus(port.get(), 0, reinterpret_cast<ULONG_PTR>(&waiting),
                                     &waiting.reading);
    }
    return true;
}

void Server::Impl::drop(Connection& client) {
    client.dead = true;
    ::CancelIoEx(client.pipe.get(), nullptr);
}

void Server::Impl::queue(Connection& client, std::string_view message) const {
    if (client.dead) return;
    if (client.output.size() + message.size() > kMaxPending) return drop(client);
    client.output += frame(message);
}

void Server::Impl::read(Connection& client) const {
    client.reading = {};
    ++client.pending;
    if (::ReadFile(client.pipe.get(), client.chunk.data(), static_cast<DWORD>(client.chunk.size()),
                   nullptr, &client.reading) != 0 ||
        ::GetLastError() == ERROR_IO_PENDING) {
        return;
    }
    --client.pending;
    drop(client);
}

void Server::Impl::flush(Connection& client) const {
    if (client.dead || !client.sending.empty() || client.output.empty()) return;
    client.sending = std::exchange(client.output, {});
    client.writing = {};
    ++client.pending;
    if (::WriteFile(client.pipe.get(), client.sending.data(),
                    static_cast<DWORD>(client.sending.size()), nullptr, &client.writing) != 0 ||
        ::GetLastError() == ERROR_IO_PENDING) {
        return;
    }
    --client.pending;
    drop(client);
}

void Server::Impl::completed(Connection& client, const OVERLAPPED* operation, bool done, DWORD size,
                             std::vector<std::pair<ClientId, std::string>>& ready) {
    --client.pending;
    if (!done) return drop(client);
    if (client.dead) return;
    if (operation == &client.writing) {
        client.sending.clear();
        return;
    }
    if (client.id == 0) {
        client.id = nextId++;
        const auto connected = std::ranges::count_if(
            connections, [](const Connection& each) { return each.id != 0 && !each.dead; });
        if (connected > static_cast<std::ptrdiff_t>(kMaxClients)) return drop(client);
    } else {
        client.input.append(client.chunk.data(), size);
        bool valid = true;
        while (auto message = unframe(client.input, valid)) {
            ready.emplace_back(client.id, std::move(*message));
        }
        if (!valid) return drop(client);
    }
    read(client);
}

void Server::Impl::run() {
    std::vector<std::pair<ClientId, std::string>> ready;
    while (true) {
        {
            const std::lock_guard guard(mutex);
            if (stopping) {
                for (Connection& client : connections) drop(client);
            } else if (std::ranges::none_of(connections, [](const Connection& each) {
                           return each.id == 0 && !each.dead;
                       })) {
                // Sem uma instância à espera, quem chegasse acharia que não há agente.
                (void)listen(false);
            }
            for (Connection& client : connections) flush(client);
            // O sistema ainda escreve em uma instância com operações pendentes, mesmo canceladas.
            std::erase_if(connections, [](const Connection& client) {
                return client.dead && client.pending == 0;
            });
            if (stopping && connections.empty()) return;
        }
        DWORD size = 0;
        ULONG_PTR key = 0;
        OVERLAPPED* operation = nullptr;
        const bool done =
            ::GetQueuedCompletionStatus(port.get(), &size, &key, &operation, INFINITE) != 0;
        if (operation == nullptr) continue; // um aviso de wake()
        ready.clear();
        {
            const std::lock_guard guard(mutex);
            completed(*reinterpret_cast<Connection*>(key), operation, done, size, ready);
        }
        // Sem a trava: quem trata o pedido responde por send(), que também a usa.
        for (auto& [id, message] : ready) handler(id, std::move(message));
    }
}

std::unique_ptr<Server> Server::open(Handler handler) {
    auto impl = std::make_unique<Impl>(std::move(handler));
    if (!prepareAddresses() || !impl->permissions.valid()) {
        log::error("agente", "a conta desta sessão não pôde ser identificada");
        return nullptr;
    }
    // Só o primeiro consegue criar o pipe, e isso garante um agente por conta.
    if (!impl->listen(true)) {
        log::error("agente", "já existe um agente em execução nesta conta");
        return nullptr;
    }
    return std::unique_ptr<Server>(new Server(std::move(impl)));
}

Server::Server(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {
    impl_->thread = std::thread([this] { impl_->run(); });
}

Server::~Server() {
    {
        const std::lock_guard guard(impl_->mutex);
        impl_->stopping = true;
    }
    impl_->wake();
    impl_->thread.join();
}

void Server::send(ClientId id, std::string_view message) {
    {
        const std::lock_guard guard(impl_->mutex);
        Impl::Connection* client = id == 0 ? nullptr : impl_->find(id);
        if (client == nullptr) return;
        impl_->queue(*client, message);
    }
    impl_->wake();
}

void Server::subscribe(ClientId id, bool indicator) {
    const std::lock_guard guard(impl_->mutex);
    Impl::Connection* client = id == 0 ? nullptr : impl_->find(id);
    if (client == nullptr) return;
    client->subscribed = true;
    client->indicator = indicator;
}

bool Server::hasSubscribers() {
    const std::lock_guard guard(impl_->mutex);
    return std::ranges::any_of(impl_->connections, &Impl::Connection::subscribed);
}

bool Server::hasIndicator() {
    const std::lock_guard guard(impl_->mutex);
    return std::ranges::any_of(impl_->connections, &Impl::Connection::indicator);
}

void Server::broadcast(std::string_view message) {
    {
        const std::lock_guard guard(impl_->mutex);
        for (Impl::Connection& client : impl_->connections) {
            if (client.subscribed) impl_->queue(client, message);
        }
    }
    impl_->wake();
}

// ---- Linha de comando ----

struct Client::Impl {
    Handle pipe;
    std::string buffer;
};

Client::Client(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
Client::~Client() = default;

std::unique_ptr<Client> Client::connect() {
    const std::wstring address = win::wide(agentAddress());
    if (address.empty()) return nullptr;
    const auto open = [&address] {
        // Quem atende pode saber qual é a conta, mas não agir em nome dela.
        return Handle(::CreateFileW(address.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr,
                                    OPEN_EXISTING, SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION,
                                    nullptr));
    };
    Handle pipe = open();
    if (!pipe && ::GetLastError() == ERROR_PIPE_BUSY &&
        ::WaitNamedPipeW(address.c_str(), kBusyPatienceMs) != 0) {
        pipe = open();
    }
    if (!pipe || !servedByThisAccount(reinterpret_cast<std::intptr_t>(pipe.get()))) return nullptr;
    return std::unique_ptr<Client>(new Client(std::make_unique<Impl>(std::move(pipe))));
}

bool Client::send(std::string_view message) {
    const std::string data = frame(message);
    DWORD written = 0;
    return ::WriteFile(impl_->pipe.get(), data.data(), static_cast<DWORD>(data.size()), &written,
                       nullptr) != 0 &&
           written == data.size();
}

std::optional<std::string> Client::receive() {
    std::array<char, 8192> chunk{};
    bool valid = true;
    while (true) {
        if (auto message = unframe(impl_->buffer, valid)) return message;
        DWORD size = 0;
        if (!valid || ::ReadFile(impl_->pipe.get(), chunk.data(), static_cast<DWORD>(chunk.size()),
                                 &size, nullptr) == 0) {
            return std::nullopt;
        }
        impl_->buffer.append(chunk.data(), size);
    }
}

} // namespace md::ipc
