// Repetição e resistência na área de trabalho isolada, pela rede de referência do PRD: trinta
// conexões seguidas (T01) e a sessão completa com imagem em movimento, medindo fluidez, atraso, som
// e memória (partes de T06, T07 e T10).
// Uso: endurance_probe [segundos] [texto|video] [largura] [altura]; o padrão é 30 s de vídeo em
// Full HD. Nada do que é tocado ou gravado vai para arquivo, então duas horas ocupam o mesmo que
// meio minuto.
#include <cstdio>
#include <format>
#include <string_view>

#include "full_session.hpp"

using namespace md;
using namespace md::test;

namespace {

constexpr int kConnections = 30;
constexpr std::size_t kTouches = 200;

// O que só dá para ler na hora, no fim de cada trecho.
struct Reading {
    Micros at{0};
    double memory = 0;
    double othersCpu = 0;
};
Reading readNow() {
    return {SteadyClock::instance().now(), residentMb(), othersCpuSeconds()};
}

// Uma linha por trecho separa o que é do MultiDisplay do que veio de outro trabalho nesta máquina e
// mostra se algo piora com o tempo.
void reportStretches(FullSession& session, const Sightings& sightings,
                     const std::vector<Painted>& painted, const std::vector<Reading>& readings) {
    std::printf("        trecho            img/s  intervalo p95/máx.  atraso p95  referência  "
                "outros programas  memória\n");
    const auto position = [&](Micros at) {
        return std::ranges::lower_bound(sightings, at, {}, &SimulatedDevice::Sighting::at);
    };
    const auto seconds = [](Micros length) { return static_cast<double>(length.count()) / 1e6; };
    for (std::size_t i = 1; i < readings.size(); ++i) {
        const Reading& from = readings[i - 1];
        const Reading& to = readings[i];
        const Sightings part(position(from.at), position(to.at));
        const std::vector<double> intervals = pictureIntervals(part);
        const double length = seconds(to.at - from.at);
        std::printf("        %5.0f a %5.0f s %8.1f %8.1f / %5.1f ms %8.1f ms %10.0f%% "
                    "%9.1f núcleos %+7.1f MB\n",
                    seconds(from.at - readings.front().at), seconds(to.at - readings.front().at),
                    static_cast<double>(part.size()) / length, percentile(intervals, 0.95),
                    percentile(intervals, 1.0), percentile(pictureDelays(part, painted), 0.95),
                    session.referenceShare(from.at, to.at) * 100,
                    (to.othersCpu - from.othersCpu) / length, to.memory - readings.front().memory);
    }
}

} // namespace

int main(int argc, char** argv) {
    const int seconds = argc > 1 ? std::atoi(argv[1]) : 30;
    const bool light = argc > 2 && std::string_view(argv[2]) == "texto";
    const Size panel = argc > 4 ? Size{std::atoi(argv[3]), std::atoi(argv[4])} : Size{1920, 1080};

    setNetwork(kReferenceNetwork);
    FullSession session(panel);
    SimulatedDevice& phone = session.phone;
    const SessionSnapshot& snapshot = session.snapshot;
    if (!check(session.pair(), "pareamento e imagem")) return 1;
    bool clean = session.leave();

    std::vector<double> waits;
    const long answered = consents();
    for (int i = 0; i < kConnections; ++i) {
        const Micros start = SteadyClock::instance().now();
        if (session.connect()) waits.push_back(elapsedMs(start));
        clean = session.leave() && clean;
    }
    report("de Conectar à primeira imagem", waits, "8000");
    check(waits.size() >= 29,
          std::format("{} de {} conexões com imagem no prazo", waits.size(), kConnections));
    check(clean, "nenhuma tela órfã");
    check(consents() == answered, "nenhuma autorização repetida");

    session.connect();
    check(session.openWindow(light ? "movimento" : "movimento textura"),
          "janela em movimento no aparelho");
    check(session.turnEverythingOn(), "as cinco funções ao mesmo tempo");
    session.startPrograms(seconds + 4);
    // Fica só o aviso em vigor, que diz em que degrau a medição começa.
    session.seen.change([&] {
        auto& steps = session.qualitySteps;
        if (!steps.empty()) steps.erase(steps.begin(), std::prev(steps.end()));
    });

    const AudioReceiver::Stats quiet = phone.engine().playback().stats();
    Observation seen;
    // Ocupado desde já para não ser confundido com um vazamento.
    seen.sightings.resize(static_cast<std::size_t>(seconds) * 61);
    seen.sightings.clear();
    (void)takeNetworkUse();
    const double cpu = cpuSeconds();
    double memory = residentMb();
    std::vector<Reading> readings{readNow()};
    const Micros began = readings.front().at;
    for (int second = 1; second <= seconds; ++second) {
        session.observe(seen, kTouches, began + Millis{1'000} * second);
        // Em ensaios curtos um trecho seria curto demais para um p95.
        if (seconds >= 100 && second % std::min(seconds / 10, 300) == 0)
            readings.push_back(readNow());
        // No começo as filas e reservas ainda se enchem; depois disso, crescer seria vazar.
        if (second == std::min(seconds / 10, 60)) memory = residentMb();
    }
    const Micros ended = SteadyClock::instance().now();
    const double spent = elapsedMs(began) / 1000.0;
    const double cpuShare = (cpuSeconds() - cpu) / spent * 100.0;
    const double growth = residentMb() - memory;
    const NetworkUse network = takeNetworkUse();
    // Agora, com os programas ainda tocando: o silêncio de quando eles terminam não é falha.
    const std::string source = session.platform.soundAtSource();
    const double silence = session.platform.silenceAtSourceMs();
    const double soundGap = session.speaker.longestMs();
    const double voiceGap = session.voice.longestMs();
    const AudioReceiver::Stats sound = phone.engine().playback().stats();

    std::printf("        imagens únicas: %.1f por segundo (meta 58)\n",
                static_cast<double>(seen.sightings.size()) / spent);
    report("intervalo entre imagens", pictureIntervals(seen.sightings),
           "25, sem pausa acima de 100");
    const std::vector<Painted> painted = paintedFrames();
    const double worstPause = reportPauses(seen.sightings, painted, seen.stalls, began);
    report("do desenho no PC à imagem decodificada", pictureDelays(seen.sightings, painted),
           "80 na rede, 50 no cabo");
    report("do toque à reação visível", seen.reactions, "110 na rede, 75 no cabo");
    session.seen.change([&] {
        std::printf("        codificação p95 %.1f ms, qualidade %dx%d a %d, câmera %.1f qps\n",
                    snapshot.metrics.encodeMs, snapshot.quality.video.width,
                    snapshot.quality.video.height, snapshot.quality.fps,
                    percentile(seen.cameraFps, 0.5));
    });
    session.printQuality(began);
    if (readings.size() > 1) reportStretches(session, seen.sightings, painted, readings);
    std::printf("        rede até o aparelho: %.1f Mb/s, %llu de %llu pacotes perdidos, fila de "
                "até %.0f ms\n",
                static_cast<double>(network.bytes) * 8 / spent / 1e6,
                static_cast<unsigned long long>(network.lost),
                static_cast<unsigned long long>(network.packets),
                static_cast<double>(network.longestQueue.count()) / 1000.0);
    std::printf("        CPU %.0f%% de um núcleo (computador e aparelho simulado juntos), memória "
                "%+.1f MB\n",
                cpuShare, growth);
    std::vector<double> starved;
    starved.reserve(seen.stalls.size());
    for (const Stall& stall : seen.stalls) starved.push_back(stall.cpu);
    std::printf(
        "        disputa pela máquina: em metade dos segundos, alguma thread esperou %.0f ms "
        "ou mais por processador; no pior, %.0f ms\n",
        percentile(starved, 0.5), percentile(starved, 1.0));

    std::printf("        som na origem: %s\n", source.c_str());
    std::printf("        som no aparelho: %llu blocos de 10 ms disfarçados, %llu atrasados, espera "
                "de %.0f ms;%s\n",
                static_cast<unsigned long long>(sound.concealed - quiet.concealed),
                static_cast<unsigned long long>(sound.late - quiet.late), sound.targetMs,
                session.speaker.gaps().c_str());
    check(worstPause <= kLongestPauseMs,
          std::format("nenhuma pausa longa nasceu no caminho da imagem (maior: {:.0f} ms)",
                      worstPause));
    // Um bloco a mais do que o silêncio que o programa já entregou é o arredondamento de 10 ms.
    check(session.speaker.heard() && soundGap <= std::max(kLongestGapMs, silence + 10),
          std::format("som contínuo no aparelho (maior falha {:.0f} ms; na origem, {:.0f} ms)",
                      soundGap, silence));
    check(session.voice.heard() && voiceGap <= kLongestGapMs,
          std::format("voz contínua no computador (maior falha {:.0f} ms)", voiceGap));
    check(growth < 32, "a memória não cresce com o tempo");
    session.seen.change([&] { check(session.allOn(), "nenhuma função caiu durante o ensaio"); });
    const double reference = session.referenceShare(began, ended) * 100;
    check(reference >= 99,
          std::format("a qualidade de referência foi mantida ({:.1f}% do tempo)", reference));
    session.waitPrograms();
    check(session.leave(), "nenhuma tela sobra no fim");
    return failures == 0 ? 0 : 1;
}
