// As telas ligadas e o lugar de cada uma, lidos e mudados pelo próprio sistema.
#pragma once

#include <functional>
#include <string>
#include <vector>

#include "md/core/types.hpp"

namespace md::layout {

// Uma saída ligada. `area` está nas coordenadas da área de trabalho.
struct Output {
    std::string name;
    int number = 0;     // só no KDE
    std::string serial; // só no GNOME e só nas telas remotas: cada uma criada tem o seu
    Size pixels;        // já com a rotação aplicada
    double scale = 1.0;
    std::vector<double> scales; // aceitas pelo ambiente; vazio quando aceita qualquer uma
    RectF area;
    // O que pedir ao ambiente.
    bool moved = false;
    bool scaled = false;
};

// Retrato das telas em um instante.
struct Desktop {
    std::vector<Output> outputs;
    // Espaço que `pixels` ocupa em uma escala. Cada ambiente arredonda de um jeito, e um ponto de
    // diferença já deixa um vão ou uma sobreposição entre as telas.
    std::function<double(double pixels, double scale)> extent;
};

// Como o ambiente em uso lê e muda as telas. Vazio onde só a pessoa pode fazer isso.
struct Environment {
    std::function<Desktop()> read; // sem nenhuma tela quando ele não responde
    std::function<bool(const Desktop&)> apply;
    // Põe todas em fila, inclusive os monitores, quando uma nasce ou muda de tamanho.
    bool shuffles = false;
};

} // namespace md::layout
