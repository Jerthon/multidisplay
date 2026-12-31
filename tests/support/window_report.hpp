// O que a janela de ensaio (touch_window) registrou.
#pragma once

#include <cstdio>
#include <fstream>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "md/core/viewport.hpp"

namespace md::test {

#ifdef _WIN32
constexpr const char* kWindowLog = "touches.log";
#else
// Na memória: a janela grava uma linha por desenho, e um disco ocupado a faria perder o ritmo.
constexpr const char* kWindowLog = "/dev/shm/touches.log";
#endif

// Tudo o que a janela de ensaio viu até agora.
struct WindowReport {
    std::map<std::string, RectF> screens; // "principal" e "segunda", em pontos lógicos
    std::vector<PointF> landings;         // onde cada dedo pousou, na ordem
    std::set<int> pressed;                // dedos que o programa ainda considera encostados
    int lifted = 0;                       // dedos que saíram sem ser cancelados
    std::string home;                     // tela em que a janela está e o tamanho dela
    Size size;
};
inline WindowReport windowReport(const char* path = kWindowLog) {
    WindowReport report;
    std::ifstream file(path);
    for (std::string line; std::getline(file, line);) {
        char name[128] = {};
        RectF area;
        PointF point;
        int type = 0;
        int finger = 0;
        if (std::sscanf(line.c_str(), "tela %127s %lfx%lf em %lf,%lf", name, &area.width,
                        &area.height, &area.x, &area.y) == 5) {
            report.screens[name] = area;
        } else if (std::sscanf(line.c_str(), "toque tipo=%d id=%d x=%lf y=%lf %127s", &type,
                               &finger, &point.x, &point.y, name) == 5) {
            if (type == 194) report.landings.push_back(point);
            if (std::string_view(name) == "saiu") {
                report.lifted += static_cast<int>(report.pressed.erase(finger));
            } else {
                report.pressed.insert(finger);
            }
        } else if (line == "cancelado") {
            report.pressed.clear();
        } else if (std::sscanf(line.c_str(), "janela %dx%d em %127s", &report.size.width,
                               &report.size.height, name) == 3) {
            report.home = name;
        } else if (std::sscanf(line.c_str(), "saiu %127s", name) == 1) {
            report.screens.erase(name);
        }
    }
    return report;
}

} // namespace md::test
