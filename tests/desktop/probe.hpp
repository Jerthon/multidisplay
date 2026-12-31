// Apoio aos ensaios com a área de trabalho do Linux: isolamento, comandos e perguntas ao ambiente.
#pragma once

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <vector>

#include "checks.hpp"
#include "window_report.hpp"

namespace md::test {

// Os ensaios congelam o portal, abrem telas e trocam o som padrão. Fora do container, fariam isso
// com a área de trabalho da pessoa.
inline const bool isolated = [] {
    if (std::filesystem::exists("/run/.containerenv")) return true;
    std::puts("Rode com tools/desktop-suite.sh, que isola a área de trabalho.");
    std::exit(2);
}();

inline bool run(const std::string& command) {
    return std::system((command + " >>/tmp/comandos.log 2>&1").c_str()) == 0;
}

inline std::vector<char> readFile(const char* path) {
    std::ifstream file(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(file), {}};
}

inline bool onGnome() {
    const char* desktop = std::getenv("XDG_CURRENT_DESKTOP");
    return desktop != nullptr && std::string_view(desktop) == "GNOME";
}

// Verdadeiro enquanto o ambiente ainda listar a saída virtual, mesmo sem janela nela.
inline bool secondScreenExists() {
    return run(onGnome() ? "gdctl show | grep -q 'remote monitor'"
                         : "kscreen-doctor -j | grep -q xdp");
}

// Janelas de autorização respondidas pelo ajudante. O KDE dos ensaios já nasce autorizado.
inline long consents() {
    std::ifstream log("/tmp/consentimento.log");
    return std::count(std::istream_iterator<std::string>(log), {}, "autorizado");
}

} // namespace md::test
