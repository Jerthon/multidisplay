// A tela de um aparelho, vista pelo agente. Quem a cria é o serviço do MultiDisplay.
#pragma once

#include <cstdint>
#include <memory>

#include "md/core/types.hpp"
#include "md/windows/monitor_pipe.hpp"
#include "md/windows/win32.hpp"

namespace md::win {

// Some da área de trabalho quando o objeto termina.
class VirtualMonitor {
  public:
    // Começa o serviço, se for preciso. Nulo quando ele não existe ou não responde.
    [[nodiscard]] static std::unique_ptr<VirtualMonitor> open(std::int32_t number);

    // Cria a tela ou muda o tamanho dela. Na primeira vez em um computador, o Windows leva alguns
    // segundos para preparar o driver.
    [[nodiscard]] MonitorStatus show(Size size);

  private:
    VirtualMonitor(std::int32_t number, Handle pipe) : number_(number), pipe_(std::move(pipe)) {}

    const std::int32_t number_;
    Handle pipe_;
};

// Verdadeiro quando o instalador deixou o serviço neste computador.
[[nodiscard]] bool monitorServiceInstalled();

} // namespace md::win
