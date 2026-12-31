// Ambiente gráfico em uso, para os poucos pontos em que KDE e GNOME se comportam de forma
// diferente.
#pragma once

#include <cstdlib>
#include <string_view>

namespace md {

// O nome pode vir acompanhado: o Ubuntu se apresenta como "ubuntu:GNOME".
[[nodiscard]] inline bool runningOn(std::string_view name) {
    const char* desktop = std::getenv("XDG_CURRENT_DESKTOP");
    return desktop != nullptr && std::string_view(desktop).find(name) != std::string_view::npos;
}

} // namespace md
