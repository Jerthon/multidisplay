// Quanto um trecho do ensaio esperou por esta máquina, para não culpar o programa por ela.
#pragma once

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <utility>

namespace md::test {

// Esperas em um período, em milissegundos. Mostram quando uma pausa veio de outro trabalho nesta
// máquina.
struct Stall {
    double cpu = 0;    // da thread deste programa que mais ficou sem processador
    double disk = 0;   // de qualquer processo do ensaio, pelo disco
    double memory = 0; // idem, por memória que o sistema tomou de volta
};

// Uma só thread que fique para trás segura a imagem, mesmo com o resto do ensaio andando.
class StallMeter {
  public:
    StallMeter() { (void)take(); }

    // O que se esperou desde a chamada anterior.
    Stall take() {
        Stall stall;
        std::map<std::string, double> waits;
        for (const auto& task : std::filesystem::directory_iterator("/proc/self/task")) {
            double ran = 0;
            double waited = 0;
            std::ifstream(task.path() / "schedstat") >> ran >> waited;
            const std::string id = task.path().filename().string();
            waits[id] = waited / 1e6;
            if (waits_.contains(id)) stall.cpu = std::max(stall.cpu, waits[id] - waits_[id]);
        }
        waits_ = std::move(waits);

        const double disk = pressure("io");
        const double memory = pressure("memory");
        stall.disk = disk - std::exchange(disk_, disk);
        stall.memory = memory - std::exchange(memory_, memory);
        return stall;
    }

  private:
    // Tempo acumulado, em milissegundos, em que algum processo do ensaio esperou pelo recurso.
    static double pressure(const std::string& resource) {
        double total = 0;
        std::string line;
        std::ifstream file("/sys/fs/cgroup/" + resource + ".pressure");
        std::getline(file, line);
        (void)std::sscanf(line.c_str(), "some %*s %*s %*s total=%lf", &total);
        return total / 1000.0;
    }

    std::map<std::string, double> waits_;
    double disk_ = 0;
    double memory_ = 0;
};

} // namespace md::test
