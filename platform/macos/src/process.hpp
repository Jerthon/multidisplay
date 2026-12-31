// Programas que o agente começa, sempre sem shell: nenhum argumento é interpretado como comando.
#pragma once

#include <string>
#include <string_view>
#include <vector>

#include <sys/types.h>

#include "md/core/clock.hpp"

namespace md {

// O primeiro argumento é o caminho do programa. `channel` vira a entrada e a saída dele; sem ele, as
// duas ficam vazias. Negativo quando o programa não pôde começar.
[[nodiscard]] pid_t startProgram(const std::vector<std::string>& arguments, int channel = -1);

// O caminho de um programa que vem ao lado deste, dentro do aplicativo.
[[nodiscard]] std::string programBeside(std::string_view name);

// Espera o programa sair e, passado o prazo, encerra-o. Falso se ele não terminou bem por conta própria.
bool endProgram(pid_t child, Micros patience);

} // namespace md
