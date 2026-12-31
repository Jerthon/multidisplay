// Execução de programas do sistema, sempre sem shell.
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "md/core/clock.hpp"

namespace md {

// Procura um executável no PATH.
[[nodiscard]] bool hasProgram(const std::string& name);

// Roda e devolve a saída padrão. Vazio quando o programa falta, falha ou passa do prazo.
[[nodiscard]] std::optional<std::string> runProgram(const std::vector<std::string>& arguments,
                                                    Micros timeout);

// Abre um programa independente, como os ajustes do sistema. Falso quando ele não existe.
[[nodiscard]] bool launchProgram(const std::vector<std::string>& arguments);

} // namespace md
