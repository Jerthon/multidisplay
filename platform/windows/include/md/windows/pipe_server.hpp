// Pipe com nome atendido por este programa, com uma thread para cada cliente.
#pragma once

#include <atomic>
#include <functional>
#include <list>
#include <string>
#include <thread>

#include "md/windows/win32.hpp"

namespace md::win {

class PipeServer {
  public:
    struct Settings {
        std::wstring name;
        std::wstring permissions; // em SDDL
        DWORD access = PIPE_ACCESS_DUPLEX;
        DWORD mode = PIPE_TYPE_BYTE;
        DWORD clients = 1; // ao mesmo tempo
        DWORD buffer = 0;
    };
    // `attend` roda na thread do cliente e volta quando ele sai ou quando `stop` acende.
    using Attend = std::function<void(HANDLE pipe)>;

    PipeServer(Settings settings, HANDLE stop, Attend attend)
        : settings_(std::move(settings)), stop_(stop), attend_(std::move(attend)) {}
    ~PipeServer(); // espera quem ainda está sendo atendido
    PipeServer(const PipeServer&) = delete;
    PipeServer& operator=(const PipeServer&) = delete;

    // Ocupa o nome. Falso quando ele já é de outro programa.
    [[nodiscard]] bool open();
    // Atende até `stop` acender ou até passar `idleMs` sem ninguém.
    void run(DWORD idleMs);

  private:
    struct Client {
        std::atomic<bool> done{false};
        std::thread thread;
    };
    enum class Arrival : std::uint8_t { Client, Room, Nobody };

    [[nodiscard]] Handle create(DWORD extra);
    // Espera um cliente em `next_` ou, sem nenhuma instância livre, que outro saia.
    [[nodiscard]] Arrival await(DWORD idleMs);
    void start(Handle pipe);
    void collect();

    const Settings settings_;
    const HANDLE stop_;
    const Attend attend_;
    const Handle left_ = newEvent();
    Handle next_;
    std::list<Client> clients_;
};

} // namespace md::win
