// As telas ligadas a este computador, como o macOS as conta.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include <CoreGraphics/CoreGraphics.h>

#include "md/core/types.hpp"

namespace md::displays {

// Como a tela de um aparelho se apresenta ao macOS, que por isto a reconhece quando ela volta. O número
// de série é o do aparelho.
inline constexpr std::uint32_t kVendor = 0x4D44;
inline constexpr std::uint32_t kModel = 1;

// As que têm lugar próprio na área de trabalho. Quem só repete outra fica de fora.
[[nodiscard]] std::vector<CGDirectDisplayID> active();
// Todas as ligadas, mesmo as que ainda não mostram nada.
[[nodiscard]] std::vector<CGDirectDisplayID> online();

// Como a mesa e a janela chamam uma tela. O número dela muda a cada vez que é ligada; isto, não.
[[nodiscard]] std::string nameOf(CGDirectDisplayID id);

// O lugar dela na área de trabalho, em que a principal começa em (0, 0).
[[nodiscard]] RectF areaOf(CGDirectDisplayID id);
// Quantos pixels cada ponto da área de trabalho ocupa.
[[nodiscard]] double scaleOf(CGDirectDisplayID id);

enum class ChangeKind : std::uint8_t {
    Alone, // deixa de repetir outra tela
    Mode,  // `first` por `second` pixels, em `points` pontos de largura
    Place, // canto em (`first`, `second`)
};
struct Change {
    ChangeKind kind = ChangeKind::Alone;
    CGDirectDisplayID display = kCGNullDirectDisplay;
    std::int32_t first = 0;
    std::int32_t second = 0;
    std::int32_t points = 0;
};
// Várias mudanças de uma vez, em um processo só para isto: quem muda uma tela deixa de ver o que acontece
// com elas depois. Falso quando o macOS recusa. Bloqueia até ele terminar.
[[nodiscard]] bool change(const std::vector<Change>& changes);

} // namespace md::displays
