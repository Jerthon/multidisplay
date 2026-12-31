// Atende os agentes das pessoas que usam este computador. Cada conexão tem no máximo uma tela.
#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <mutex>

#include "md/core/types.hpp"
#include "md/windows/monitor_pipe.hpp"
#include "md/windows/pipe_server.hpp"

namespace md::win {

class Server {
  public:
    // Quem cria e desfaz as telas. Chamadas de qualquer thread.
    struct Screens {
        std::function<MonitorStatus(std::uint32_t number, Size size)> show;
        std::function<void(std::uint32_t number)> remove;
    };
    // `stop` é o evento que pede para encerrar.
    Server(Screens screens, HANDLE stop);
    Server(const Server&) = delete;
    Server& operator=(const Server&) = delete;

    // Volta com `stop` ou depois de algum tempo sem ninguém: o serviço só fica de pé enquanto é usado.
    void run();

  private:
    void attend(HANDLE pipe);
    [[nodiscard]] MonitorStatus handle(const MonitorRequest& request, std::uint32_t& owned);

    const Screens screens_;
    const HANDLE stop_;
    std::mutex mutex_;
    std::array<bool, kLastMonitor + 1> taken_{}; // por número de aparelho
    PipeServer pipe_;                            // por último: as threads dele usam os anteriores
};

} // namespace md::win
