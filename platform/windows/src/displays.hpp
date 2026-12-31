// Os monitores deste computador, com o que a mesa, a captura e o toque precisam saber de cada um.
#pragma once

#include <cstdint>
#include <optional>
#include <set>
#include <string>
#include <tuple>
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
    // Só na tela de um aparelho: o monitor cuja imagem ela repete, chamado como em `device`.
    std::wstring twin;
};

[[nodiscard]] std::vector<Display> displays();
// Descobre quais telas de aparelhos repetem outra: duas no mesmo lugar mostram a mesma imagem.
void findTwins(std::vector<Display>& found);
// A tela de um aparelho. Vazia enquanto ela não estiver na área de trabalho.
[[nodiscard]] std::optional<Display> displayOf(std::int32_t owner);

// Põe na área de trabalho a tela que o Windows ligou, mas deixou de fora. Sem efeito enquanto ele não a
// liga.
void extendTo(std::int32_t owner);
// O mesmo que escolher Estender em Windows + P.
void extendAll();
// Falso quando ela não oferece este tamanho.
[[nodiscard]] bool resize(const Display& display, Size pixels);

// Os monitores ligados a este computador, em uso ou não: a placa e a saída de cada um. Uma tela de
// aparelho criada de novo ganha outra placa, e por isso conta como outro monitor.
using MonitorSet = std::set<std::tuple<LONG, DWORD, UINT32>>;
[[nodiscard]] MonitorSet connectedMonitors();

// O monitor principal, se for da pessoa.
[[nodiscard]] std::optional<Display> mainMonitor();
// Devolve o lugar de principal ao monitor com este nome, sem mudar a posição de um em relação ao outro.
void keepMain(const std::string& name);

// Como a mesa lê e muda as telas.
[[nodiscard]] layout::Environment desktopLayout();

} // namespace md::win
