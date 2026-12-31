// Precisão do toque: do dedo no aparelho simulado até a janela de ensaio.
#pragma once

#include <cmath>
#include <cstdio>
#include <thread>
#include <vector>

#include "checks.hpp"
#include "simulated_device.hpp"
#include "window_report.hpp"

namespace md::test {

// Cem toques em uma grade, no ritmo de um dedo apressado. Conta os que a janela recebeu, na ordem,
// a menos de 1% do ponto tocado em cada eixo. Um toque fora do lugar ou repetido zera o resultado.
inline int touchGrid(SimulatedDevice& phone, Size view, double scale,
                     const char* log = kWindowLog) {
    const std::size_t before = windowReport(log).landings.size();
    std::vector<PointF> wanted;
    for (int i = 0; i < 100; ++i) {
        wanted.push_back({view.width * (i % 10 + 0.5) / 10, view.height * (i / 10 + 0.5) / 10});
        phone.engine().touch({{1, TouchPhase::Down, wanted.back()}});
        std::this_thread::sleep_for(Millis{40});
        phone.engine().touch({{1, TouchPhase::Up, wanted.back()}});
        std::this_thread::sleep_for(Millis{25});
    }
    eventually([&] { return windowReport(log).landings.size() >= before + wanted.size(); }, 3'000);
    const std::vector<PointF> all = windowReport(log).landings;
    std::size_t next = before;
    int hits = 0;
    for (const PointF& point : wanted) {
        const bool landed = next < all.size() &&
                            std::abs(all[next].x * scale - point.x) <= view.width / 100.0 &&
                            std::abs(all[next].y * scale - point.y) <= view.height / 100.0;
        if (landed) {
            ++next;
            ++hits;
        } else {
            std::printf("        o toque em %.0f,%.0f não chegou\n", point.x, point.y);
        }
    }
    if (next == all.size()) return hits;
    std::printf("        a janela recebeu %zu toques fora do lugar\n", all.size() - next);
    return 0;
}

} // namespace md::test
