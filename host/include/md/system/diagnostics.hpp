// Verificação do computador (RF01): o que funciona, o que falta e como resolver.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace md {

// Warning ainda funciona, com alguma perda. Missing impede a função.
enum class CheckResult : std::uint8_t { Ok, Warning, Missing };

// Um item do diagnóstico, com a explicação e a saída para quem lê.
struct SystemCheck {
    std::string id;
    std::string title;
    CheckResult result = CheckResult::Ok;
    std::string detail;
    std::string fix; // vazio quando não há o que fazer
};

// Pode levar alguns segundos: experimenta codecs e consulta o ambiente de trabalho.
[[nodiscard]] std::vector<SystemCheck> diagnoseSystem();

// Abre os ajustes de tela do sistema. Falso quando nenhum programa conhecido existe.
[[nodiscard]] bool openDisplaySettings();

} // namespace md
