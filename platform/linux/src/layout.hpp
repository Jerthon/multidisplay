// Leitura e mudança das telas nos ambientes do Linux que oferecem isso: KDE Plasma e GNOME. Nos demais,
// a pessoa usa os ajustes do sistema.
#pragma once

#include "md/host/layout.hpp"

namespace md::layout {

// Pelo kscreen-doctor, que faz parte do Plasma.
namespace kde {
[[nodiscard]] Desktop read();
[[nodiscard]] bool apply(const Desktop& desktop);
} // namespace kde

// Pela interface que os ajustes do próprio GNOME usam.
namespace gnome {
[[nodiscard]] Desktop read();
[[nodiscard]] bool apply(const Desktop& desktop);
} // namespace gnome

} // namespace md::layout
