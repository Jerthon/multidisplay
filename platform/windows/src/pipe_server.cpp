#include "md/windows/pipe_server.hpp"

#include <array>
#include <utility>

namespace md::win {

PipeServer::~PipeServer() {
    for (Client& client : clients_) client.thread.join();
}

Handle PipeServer::create(DWORD extra) {
    Permissions permissions(settings_.permissions);
    if (!permissions.valid()) return {};
    return Handle(::CreateNamedPipeW(
        settings_.name.c_str(), settings_.access | FILE_FLAG_OVERLAPPED | extra,
        settings_.mode | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, settings_.clients,
        settings_.buffer, settings_.buffer, 0, permissions.get()));
}

bool PipeServer::open() {
    next_ = create(FILE_FLAG_FIRST_PIPE_INSTANCE);
    return static_cast<bool>(next_);
}

void PipeServer::run(DWORD idleMs) {
    while (true) {
        const Arrival arrival = await(idleMs);
        if (arrival == Arrival::Nobody) return;
        if (arrival == Arrival::Client) start(std::move(next_));
        // Com todas as instâncias ocupadas, a próxima só nasce quando alguém sair.
        if (!next_) next_ = create(0);
    }
}

PipeServer::Arrival PipeServer::await(DWORD idleMs) {
    const Handle arrived = newEvent();
    OVERLAPPED waiting{};
    waiting.hEvent = arrived.get();
    // Quem chega entre a criação e a espera não gera aviso.
    if (next_ && ::ConnectNamedPipe(next_.get(), &waiting) == 0 &&
        ::GetLastError() == ERROR_PIPE_CONNECTED) {
        ::SetEvent(arrived.get());
    }
    const std::array<HANDLE, 3> events{stop_, left_.get(), arrived.get()};
    while (true) {
        ::ResetEvent(left_.get());
        collect();
        const DWORD event = ::WaitForMultipleObjects(next_ ? 3 : 2, events.data(), FALSE,
                                                     clients_.empty() ? idleMs : INFINITE);
        if (event == WAIT_OBJECT_0 + 2) return Arrival::Client;
        const bool left = event == WAIT_OBJECT_0 + 1;
        if (left && next_) continue;
        if (next_) {
            DWORD size = 0;
            ::CancelIoEx(next_.get(), &waiting);
            ::GetOverlappedResult(next_.get(), &waiting, &size, TRUE);
        }
        return left ? Arrival::Room : Arrival::Nobody;
    }
}

void PipeServer::start(Handle pipe) {
    Client& client = clients_.emplace_back();
    client.thread = std::thread([this, &client, own = std::move(pipe)]() mutable {
        attend_(own.get());
        own.reset();
        client.done = true;
        ::SetEvent(left_.get());
    });
}

void PipeServer::collect() {
    std::erase_if(clients_, [](Client& client) {
        if (!client.done) return false;
        client.thread.join();
        return true;
    });
}

} // namespace md::win
