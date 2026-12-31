// Os monitores deste computador, com o que a mesa, a captura e o toque precisam saber de cada um.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include <windows.h>

#include "md/core/types.hpp"
#include "md/host/layout.hpp"

namespace md::win {

// Um monitor em uso.
struct Display {
    std::wstring device;    // como o Windows o chama agora, na forma "\\.\DISPLAY3"
    std::string name;       // o que o identifica sempre que estiver ligado
    std::int32_t owner = 0; // número do aparelho dono da tela; zero nos monitores da pessoa
    POINT corner{};         // na área de trabalho, em que o principal começa em (0, 0)
    Size pixels;
    double scale = 1.0;
    std::vector<double> scales; // as que o Windows aceita nele
};

[[nodiscard]] std::vector<Display> displays();
// A tela de um aparelho. Vazia enquanto ela não estiver na área de trabalho.
[[nodiscard]] std::optional<Display> displayOf(std::int32_t owner);

// Põe na área de trabalho a tela que o Windows ligou, mas deixou de fora ou repetindo outra. Sem efeito
// enquanto ele não a liga.
void extendTo(std::int32_t owner);
// Falso quando ela não oferece este tamanho.
[[nodiscard]] bool resize(const Display& display, Size pixels);

// O monitor principal, se for da pessoa.
[[nodiscard]] std::optional<Display> mainMonitor();
// Devolve o lugar de principal ao monitor com este nome, sem mudar a posição de um em relação ao outro.
void keepMain(const std::string& name);

// Como a mesa lê e muda as telas.
[[nodiscard]] layout::Environment desktopLayout();

} // namespace md::win
