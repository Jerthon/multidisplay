// Rede ruim com a sessão completa (T08): a rede de referência cai para 8 Mb/s com 2% de perda e
// depois volta. Confere se a pessoa é avisada, se a imagem se adapta sem acumular atraso, se o
// resto continua funcionando e se a qualidade volta sozinha sem mexer nas janelas.
#include <cstdio>
#include <format>

#include "full_session.hpp"

using namespace md;
using namespace md::test;

namespace {

constexpr int kGoodSeconds = 10;
constexpr int kShockSeconds = 10; // o susto da queda é medido à parte
constexpr int kPoorSeconds = 40;
constexpr int kRecoveryLimit = 70;
constexpr double kPoorDelayMs = 120.0; // meta do PRD para o perfil de contingência

double secondsSince(Micros origin, Micros at) {
    return static_cast<double>((at - origin).count()) / 1e6;
}

void describe(const char* when, const Observation& seen, const std::vector<Painted>& painted,
              const NetworkUse& network) {
    const auto seconds = static_cast<double>(seen.stalls.size());
    std::printf("        %s: %.1f imagens por segundo, %.1f Mb/s na rede, %.1f%% de perda, fila de "
                "até %.0f ms no roteador\n",
                when, static_cast<double>(seen.sightings.size()) / seconds,
                static_cast<double>(network.bytes) * 8 / seconds / 1e6,
                100.0 * static_cast<double>(network.lost) / static_cast<double>(network.packets),
                static_cast<double>(network.longestQueue.count()) / 1000.0);
    report("  intervalo entre imagens", pictureIntervals(seen.sightings), "sem meta aqui");
    report("  do desenho no PC à imagem decodificada", pictureDelays(seen.sightings, painted),
           "120 em contingência");
    report("  do toque à reação visível", seen.reactions, "sem meta aqui");
}

} // namespace

int main() {
    setNetwork(kReferenceNetwork);
    FullSession session({1920, 1080});
    const SessionSnapshot& snapshot = session.snapshot;
    if (!check(session.pair(), "pareamento e imagem")) return 1;
    check(session.openWindow("movimento textura"), "janela em movimento no aparelho");
    check(session.turnEverythingOn(), "as cinco funções ao mesmo tempo");
    session.startPrograms(kGoodSeconds + kShockSeconds + kPoorSeconds + kRecoveryLimit + 20);
    const auto observe = [&](int seconds) {
        Observation seen;
        (void)takeNetworkUse();
        const Micros began = SteadyClock::instance().now();
        for (int second = 1; second <= seconds; ++second) {
            session.observe(seen, 10'000, began + Millis{1'000} * second);
        }
        return std::pair(std::move(seen), takeNetworkUse());
    };

    const auto good = observe(kGoodSeconds);
    msg::ScreenConfig before;
    session.seen.change([&] {
        before = snapshot.screen;
        check(snapshot.quality.level == 0, "na rede de referência, qualidade de referência");
        session.qualitySteps.clear();
    });
    const WindowReport arranged = windowReport();

    setNetwork(kPoorNetwork);
    const Micros fell = SteadyClock::instance().now();
    const auto shock = observe(kShockSeconds);
    const double quietShock = session.speaker.longestMs();
    const auto poor = observe(kPoorSeconds);
    session.seen.change([&] {
        const auto& steps = session.qualitySteps;
        const auto warning = std::ranges::find(steps, Reason::Congestion,
                                               [](const auto& step) { return step.notice.cause; });
        check(warning != steps.end(), "o computador avisa que reduziu por causa da rede");
        check(std::none_of(warning, steps.end(),
                           [](const auto& step) { return step.notice.cause == Reason::None; }),
              "o aviso não pisca: fica enquanto a rede está ruim");
        check(snapshot.phase == HostPhase::Connected && session.allOn(),
              "a sessão e as cinco funções resistem à rede ruim");
    });
    const Reason shown = session.phone.read([&] { return session.phone.snapshot.quality.cause; });
    check(shown == Reason::Congestion, "o aparelho mostra a mesma causa");

    setNetwork(kReferenceNetwork);
    const Micros restored = SteadyClock::instance().now();
    Observation recovering;
    bool recovered = false;
    for (int second = 1; second <= kRecoveryLimit && !recovered; ++second) {
        session.observe(recovering, 10'000, restored + Millis{1'000} * second);
        recovered = session.seen.read([&] { return snapshot.quality.level == 0; });
    }
    const double recovery = secondsSince(restored, SteadyClock::instance().now());
    const auto after = observe(kGoodSeconds);

    const std::vector<Painted> painted = paintedFrames();
    describe("rede de referência", good.first, painted, good.second);
    describe("os primeiros segundos de rede ruim", shock.first, painted, shock.second);
    describe("rede ruim", poor.first, painted, poor.second);
    describe("de volta à rede de referência", after.first, painted, after.second);
    std::printf("        maior silêncio no som: %.0f ms na queda, %.0f ms no ensaio todo\n",
                quietShock, session.speaker.longestMs());
    session.printQuality(fell);

    const double delay = percentile(pictureDelays(poor.first.sightings, painted), 0.95);
    check(!poor.first.sightings.empty() && delay <= kPoorDelayMs,
          std::format("a imagem não acumula atraso na rede ruim (p95 {:.0f} ms)", delay));
    check(recovered, std::format("a qualidade de referência volta em {:.0f} s", recovery));
    session.seen.change([&] {
        check(snapshot.screen.display == before.display && snapshot.screen.layout == before.layout,
              "a área da tela nunca mudou de tamanho");
        check(session.allOn(), "nenhuma função caiu durante o ensaio");
    });
    const WindowReport kept = windowReport();
    check(kept.home == arranged.home && kept.size == arranged.size, "a janela não saiu do lugar");
    session.waitPrograms();
    check(session.leave(), "nenhuma tela sobra no fim");
    return failures == 0 ? 0 : 1;
}
