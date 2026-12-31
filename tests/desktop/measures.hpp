// Medições comuns aos ensaios longos: percentis, silêncios no som, atraso da imagem e a origem de
// cada pausa.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <format>
#include <fstream>
#include <map>
#include <mutex>
#include <span>
#include <string>
#include <vector>

#include <sys/resource.h>
#include <unistd.h>

#include "md/core/clock.hpp"
#include "probe.hpp"
#include "simulated_device.hpp"
#include "stall_meter.hpp"

namespace md::test {

constexpr double kLongestGapMs = 40.0;    // meta do PRD para o som
constexpr double kLongestPauseMs = 100.0; // meta do PRD para a imagem

inline double elapsedMs(Micros since) {
    return static_cast<double>((SteadyClock::instance().now() - since).count()) / 1000.0;
}

// Percentil pelo posto mais próximo, como no PRD.
inline double percentile(std::vector<double> values, double rank) {
    if (values.empty()) return 0.0;
    std::ranges::sort(values);
    const double position = std::ceil(rank * static_cast<double>(values.size())) - 1;
    return values[static_cast<std::size_t>(std::max(position, 0.0))];
}

inline void report(const char* what, const std::vector<double>& values, const char* target) {
    std::printf("        %s: mediana %.1f, p95 %.1f, máximo %.1f ms em %zu amostras (meta %s)\n",
                what, percentile(values, 0.5), percentile(values, 0.95), percentile(values, 1.0),
                values.size(), target);
    std::fflush(stdout);
}

inline double residentMb() {
    long pages = 0;
    std::ifstream("/proc/self/statm") >> pages >> pages;
    return static_cast<double>(pages * sysconf(_SC_PAGESIZE)) / 1048576.0;
}

inline double cpuSeconds() {
    rusage usage{};
    getrusage(RUSAGE_SELF, &usage);
    return static_cast<double>(usage.ru_utime.tv_sec + usage.ru_stime.tv_sec) +
           static_cast<double>(usage.ru_utime.tv_usec + usage.ru_stime.tv_usec) / 1e6;
}

// Processador gasto por programas de fora do ensaio: o da máquina inteira menos o do container.
inline double othersCpuSeconds() {
    std::string label;
    double user = 0, low = 0, system = 0, idle = 0, waiting = 0, hard = 0, soft = 0, own = 0;
    std::ifstream("/proc/stat") >> label >> user >> low >> system >> idle >> waiting >> hard >>
        soft;
    std::ifstream("/sys/fs/cgroup/cpu.stat") >> label >> own;
    return (user + low + system + hard + soft) / static_cast<double>(sysconf(_SC_CLK_TCK)) -
           own / 1e6;
}

// Silêncios dentro de um tom contínuo. A contagem segue de um trecho para outro.
class GapMeter {
  public:
    // `step` pula os canais que repetem o primeiro.
    void add(std::span<const float> samples, std::size_t step = 1) {
        const std::lock_guard lock(mutex_);
        for (std::size_t i = 0; i < samples.size(); i += step, ++position_) {
            if (std::abs(samples[i]) < 0.02F) {
                ++silent_;
                if (heard_) longest_ = std::max(longest_, silent_);
                continue;
            }
            if (heard_ && ms(silent_) > kLongestGapMs) {
                gaps_ +=
                    std::format(" {:.0f} ms aos {:.1f} s;", ms(silent_), ms(position_) / 1000.0);
            }
            silent_ = 0;
            heard_ = true;
        }
    }
    // Inclui o silêncio ainda em curso: só vale enquanto o programa que produz o som está tocando.
    [[nodiscard]] double longestMs() const {
        const std::lock_guard lock(mutex_);
        return ms(longest_);
    }
    [[nodiscard]] bool heard() const {
        const std::lock_guard lock(mutex_);
        return heard_;
    }
    [[nodiscard]] std::string gaps() const {
        const std::lock_guard lock(mutex_);
        return gaps_;
    }

  private:
    static double ms(std::size_t samples) { return static_cast<double>(samples) / 48.0; }

    mutable std::mutex mutex_;
    std::size_t position_ = 0;
    std::size_t silent_ = 0;
    std::size_t longest_ = 0;
    bool heard_ = false;
    std::string gaps_;
};

// Quando a janela desenhou cada quadro, na ordem.
struct Painted {
    unsigned code = 0;
    long long at = 0;
};
inline std::vector<Painted> paintedFrames() {
    std::vector<Painted> frames;
    std::ifstream file(kWindowLog);
    for (std::string line; std::getline(file, line);) {
        Painted frame;
        if (std::sscanf(line.c_str(), "quadro %u %lld", &frame.code, &frame.at) == 2)
            frames.push_back(frame);
    }
    return frames;
}

using Sightings = std::vector<SimulatedDevice::Sighting>;

inline std::vector<double> pictureIntervals(const Sightings& sightings) {
    std::vector<double> intervals;
    for (std::size_t i = 1; i < sightings.size(); ++i) {
        intervals.push_back(static_cast<double>((sightings[i].at - sightings[i - 1].at).count()) /
                            1000.0);
    }
    return intervals;
}

// Do instante em que a janela desenhou cada quadro até ele sair do decodificador do aparelho.
inline std::vector<double> pictureDelays(const Sightings& sightings,
                                         const std::vector<Painted>& painted) {
    std::map<unsigned, std::vector<long long>> times; // por número, em ordem de tempo
    for (const Painted& frame : painted) times[frame.code].push_back(frame.at);
    std::vector<double> delays;
    for (const auto& seen : sightings) {
        const auto& candidates = times[seen.code];
        const auto next = std::ranges::upper_bound(candidates, seen.at.count());
        if (next == candidates.begin()) continue;
        const double delay = static_cast<double>(seen.at.count() - *std::prev(next)) / 1000.0;
        if (delay < 2'000) delays.push_back(delay); // o número se repete a cada quatro segundos
    }
    return delays;
}

// Diz onde nasceu cada pausa longa: no programa que desenha, na captura ou no caminho até o
// aparelho. Devolve a maior das que não têm outra explicação: ninguém transmite o que não foi
// desenhado, nem trabalha sem processador.
inline double reportPauses(const Sightings& sightings, const std::vector<Painted>& painted,
                           const std::vector<Stall>& stalls, Micros began) {
    constexpr double kWorthTelling = 50.0;
    constexpr double kFrameMs = 1000.0 / 60;
    double worst = 0;
    for (std::size_t i = 1; i < sightings.size(); ++i) {
        const auto& from = sightings[i - 1];
        const auto& to = sightings[i];
        const double pause = static_cast<double>((to.at - from.at).count()) / 1000.0;
        if (pause < kWorthTelling) {
            worst = std::max(worst, pause);
            continue;
        }
        // Do último desenho antes da pausa ao primeiro depois dela: uma janela que parou de vez não
        // deixa nenhum no meio.
        long long longest = 0;
        auto it = std::ranges::lower_bound(painted, from.at.count() - 100'000, {}, &Painted::at);
        for (; it != painted.end(); ++it) {
            if (it != painted.begin()) longest = std::max(longest, it->at - std::prev(it)->at);
            if (it->at > to.at.count()) break;
        }
        const double still = static_cast<double>(longest) / 1000.0;
        const double uncaptured =
            static_cast<double>((to.captured - from.captured).count()) / 1000.0;
        const auto slot = [&](Micros at) {
            return std::min(static_cast<std::size_t>((at - began).count() / 1'000'000),
                            stalls.size() - 1);
        };
        Stall stall;
        for (std::size_t second = slot(from.at); second <= slot(to.at); ++second) {
            stall.cpu += stalls[second].cpu;
            stall.disk += stalls[second].disk;
        }
        const double enough = pause - 2 * kFrameMs;
        // Sem desenho, mas com um quadro preso no meio, a pausa ainda é do caminho.
        const bool undrawn = still >= enough && uncaptured >= enough;
        if (!undrawn && stall.cpu < enough) worst = std::max(worst, pause);
        std::printf("        pausa de %.0f ms aos %.1f s: %.0f ms sem desenho no programa, %.0f ms "
                    "entre as capturas; até %.0f ms sem processador e %.0f ms à espera do disco\n",
                    pause, static_cast<double>((from.at - began).count()) / 1e6, still, uncaptured,
                    stall.cpu, stall.disk);
    }
    return worst;
}

} // namespace md::test
