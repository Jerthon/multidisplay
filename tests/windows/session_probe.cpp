// Ensaio de ponta a ponta em um Windows de verdade, com o MultiDisplay instalado: o computador de um lado
// e dois aparelhos simulados do outro, ligados por TCP, TLS e WebRTC. As telas são criadas pelo serviço e
// pelo driver, e as conferências vêm de quem está de fora: a janela de ensaio e o próprio Windows.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <format>
#include <optional>
#include <stop_token>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "checks.hpp"
#include "displays.hpp"
#include "md/host/engine.hpp"
#include "md/system/computer.hpp"
#include "programs.hpp"
#include "simulated_device.hpp"
#include "touch_grid.hpp"

using namespace md;
using namespace md::test;

namespace {

constexpr Size kSecondPanel{1280, 800};
// Na primeira tela de todas, o Windows ainda instala o driver nela.
constexpr int kFirstScreenMs = 60'000;

struct Phone {
    Phone(int order, Size size, double voice)
        : device(*win::decoder(), size, voice), panel(size), number(order),
          log(std::format("janela-{}.log", order)) {}
    [[nodiscard]] FeatureState state(Feature f) {
        return device.read([&] { return device.state(f); });
    }
    SimulatedDevice device;
    Size panel;
    const int number;
    const std::string log;
};

void printDisplays() {
    for (const win::Display& each : win::displays()) {
        std::printf("        %s: %dx%d em %ld,%ld, %.0f%%, aparelho %d\n",
                    win::narrow(each.device).c_str(), each.pixels.width, each.pixels.height,
                    each.corner.x, each.corner.y, each.scale * 100, each.owner);
    }
}

// Mostra as telas a cada mudança, com o tempo decorrido.
void followDisplays(const std::stop_token& stop) {
    const Micros begin = SteadyClock::instance().now();
    std::vector<std::pair<std::int32_t, std::pair<LONG, LONG>>> before;
    while (!stop.stop_requested()) {
        std::vector<std::pair<std::int32_t, std::pair<LONG, LONG>>> now;
        for (const win::Display& each : win::displays()) {
            now.push_back({each.owner, {each.corner.x, each.corner.y}});
        }
        if (now != before) {
            std::printf(
                "        aos %lld ms:\n",
                static_cast<long long>((SteadyClock::instance().now() - begin).count() / 1'000));
            printDisplays();
            before = std::move(now);
        }
        std::this_thread::sleep_for(Millis{20});
    }
}

// A tela do aparelho encostada no monitor, no ponto, no tamanho e na escala pedidos. O Windows conta tudo
// em pixels, seja qual for a escala.
bool beside(const Phone& phone, Side side, Align align, double scale) {
    const auto place = [&] {
        const std::optional<win::Display> ours = win::displayOf(phone.number);
        const std::optional<win::Display> main = win::mainMonitor();
        if (!ours || !main || ours->pixels != phone.panel || std::abs(ours->scale - scale) > 0.01) {
            return false;
        }
        const bool sideways = side == Side::Right || side == Side::Left;
        const long offset = sideways ? ours->corner.y : ours->corner.x;
        const std::int32_t spare = sideways ? main->pixels.height - ours->pixels.height
                                            : main->pixels.width - ours->pixels.width;
        if (std::abs(static_cast<double>(offset) - spare * static_cast<int>(align) / 2.0) > 1) {
            return false;
        }
        switch (side) {
        case Side::Right: return ours->corner.x == main->pixels.width;
        case Side::Left: return ours->corner.x == -ours->pixels.width;
        case Side::Above: return ours->corner.y == -ours->pixels.height;
        case Side::Below: return ours->corner.y == main->pixels.height;
        }
        return false;
    };
    if (eventually(place, 8'000)) return true;
    printDisplays();
    return false;
}

// Uma janela de ensaio que ocupa a tela com este nome.
void openWindow(const std::string& output, const std::string& log) {
    // Sem aspas no nome, que o cmd as trocaria de lugar.
    std::system(std::format("start /b touch_window.exe saida={} >{} 2>&1", output, log).c_str());
}
void closeWindows() {
    std::system("taskkill /f /im touch_window.exe >nul 2>&1");
}

} // namespace

int main() {
    if (std::getenv("CI") == nullptr) {
        std::puts("Este ensaio cria telas, toca e mexe no som. Só roda, com CI=1, em um Windows de "
                  "ensaio.");
        return 2;
    }
    // Sem isto, o Windows daria a este programa medidas já corrigidas pela escala.
    ::SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    std::printf("Antes de tudo:\n");
    printDisplays();

    Computer computer;
    const HostAbilities abilities = computer.platform(1)->abilities();
    const auto offered = [&](Feature f) { return abilities.available[index(f)]; };
    std::printf("        codificador: %s\n", abilities.encoder.c_str());
    for (const Feature f : kAllFeatures) {
        std::printf("        %s: %s\n", std::string(toString(f)).c_str(),
                    offered(f) ? "sim" : "não");
    }
    if (!check(offered(Feature::Screen) && offered(Feature::Touch),
               "o computador oferece a tela e o toque")) {
        return 1;
    }
    if (!check(win::decoder().has_value(), "há um decodificador para o aparelho simulado"))
        return 1;

    Observed seen;
    HostSnapshot snapshot;
    HostSettings settings;
    settings.displayName = "PC de ensaio";
    auto host = std::make_unique<HostEngine>(HostEngine::Config{
        *Identity::create(), "[]", [](const std::string&) { return true; }, settings,
        [&](std::int32_t number) { return computer.platform(number); }, [](const HostSettings&) {},
        [&](const HostSnapshot& s) { seen.change([&] { snapshot = s; }); }, [](std::int32_t) {}});
    auto listener = TcpListener::open({"127.0.0.1", 0}, {}, [&](auto channel, const auto& peer) {
        host->accept({std::move(channel), RouteKind::Lan, "127.0.0.1", peer});
    });
    if (!check(listener != nullptr, "o computador aceita conexões")) return 1;

    const auto of = [&](const Phone& phone) {
        return seen.read([&] {
            const auto found = std::ranges::find(snapshot.sessions, toHex(phone.device.id()),
                                                 &SessionSnapshot::deviceId);
            return found != snapshot.sessions.end() ? *found : SessionSnapshot{};
        });
    };
    const auto pair = [&](Phone& phone, int limit) {
        host->openPairing(listener->endpoint());
        seen.wait([&] { return !snapshot.pairing.uri.empty(); });
        phone.device.engine().connect(
            *Invite::parse(seen.read([&] { return snapshot.pairing.uri; })));
        if (!seen.wait([&] { return snapshot.pairing.asking; })) return false;
        host->answerPairing(true);
        return eventually([&] { return phone.device.decodedFrames > 0; }, limit);
    };
    // Parada, a tela ainda manda dez quadros por segundo. Menos que isso é imagem congelada.
    const auto flows = [](Phone& phone) {
        const int shown = phone.device.decodedFrames;
        return eventually([&] { return phone.device.decodedFrames >= shown + 5; }, 2'000);
    };
    const auto touchOn = [&](Phone& phone) {
        host->session(phone.device.id())->setFeature(Feature::Touch, true);
        return eventually([&] { return phone.state(Feature::Touch) == FeatureState::On; });
    };
    // A janela cobre a tela no tamanho certo, e o aparelho a mostra com as cores certas.
    const auto filled = [&](Phone& phone, double scale) {
        const auto covers = [&] {
            const WindowReport report = windowReport(phone.log.c_str());
            return std::abs(report.size.width - phone.panel.width / scale) <= 1 &&
                   std::abs(report.size.height - phone.panel.height / scale) <= 1;
        };
        if (eventually([&] { return covers() && phone.device.seesTestWindow(phone.panel); },
                       10'000)) {
            return true;
        }
        const WindowReport report = windowReport(phone.log.c_str());
        const auto corner = phone.device.colorAt(40, 25);
        std::printf("        a janela tem %dx%d, e o aparelho vê %d,%d,%d no canto\n",
                    report.size.width, report.size.height, corner[0], corner[1], corner[2]);
        return false;
    };
    const auto openOn = [](const Phone& phone) {
        const auto display = win::displayOf(phone.number);
        if (display) openWindow(win::narrow(display->device), phone.log);
        return display.has_value();
    };
    const auto nothingStuck = [](const Phone& phone) {
        return eventually([&] { return windowReport(phone.log.c_str()).pressed.empty(); }, 1'000);
    };
    const auto grid = [](Phone& phone, double scale) {
        return touchGrid(phone.device, phone.panel, scale, phone.log.c_str());
    };

    // ---- Uma tela ----
    Phone first(1, SimulatedDevice::kPanel, 700);
    if (!check(pair(first, kFirstScreenMs), "o aparelho conecta e recebe a primeira imagem")) {
        const SessionSnapshot now = of(first);
        std::printf("        sessão %s, tela %s (%s)\n", std::string(toString(now.phase)).c_str(),
                    std::string(toString(now.features[0].state)).c_str(),
                    std::string(toString(now.features[0].reason)).c_str());
        printDisplays();
        return 1;
    }
    const auto session = host->session(first.device.id());
    printDisplays();
    if (const auto main = win::mainMonitor();
        check(main.has_value(), "o monitor continua sendo o principal")) {
        openWindow(win::narrow(main->device), "principal.log");
    }
    check(openOn(first), "a tela do aparelho está na área de trabalho");
    const double suggested = win::displayOf(1) ? win::displayOf(1)->scale : 1.0;
    check(filled(first, suggested), "uma janela aberta nela aparece no aparelho");
    check(beside(first, Side::Right, Align::Start, suggested), "ela fica à direita do monitor");
    check(touchOn(first), "toque ligado pelo computador");

    struct Arrangement {
        Side side;
        Align align;
        double scale;
        const char* name;
    };
    constexpr std::array<Arrangement, 4> kArrangements{
        {{Side::Left, Align::Center, 1.25, "à esquerda, centralizada, em 125%"},
         {Side::Above, Align::End, 1.5, "acima, alinhada à direita, em 150%"},
         {Side::Below, Align::Center, 1.0, "abaixo, centralizada, em 100%"},
         {Side::Right, Align::Start, 1.25, "à direita, alinhada em cima, em 125%"}}};
    for (const Arrangement& wanted : kArrangements) {
        // Um dedo encosta no instante em que a tela muda de lugar e só sai depois.
        first.device.engine().touch({{1, TouchPhase::Down, {500, 400}}});
        std::this_thread::sleep_for(Millis{100});
        session->arrange({wanted.scale, Spot{wanted.side, wanted.align}});
        check(beside(first, wanted.side, wanted.align, wanted.scale),
              std::format("tela {}", wanted.name));
        first.device.engine().touch({{1, TouchPhase::Up, {500, 400}}});
        check(nothingStuck(first), "nenhum dedo fica preso no programa");
        check(filled(first, wanted.scale), "a janela a ocupa inteira, no tamanho novo");
        check(flows(first), "a imagem continua chegando ao aparelho");
        const int hits = grid(first, wanted.scale);
        check(hits >= 99, std::format("{} de 100 toques no ponto certo", hits));
    }

    // ---- Som, voz e câmera, no que este computador oferecer ----
    if (offered(Feature::Playback)) {
        session->setFeature(Feature::Playback, true);
        check(first.device.wait([&] { return first.device.playing; }), "som ligado");
        (void)first.device.takeHeard();
        {
            const win::Playback music({}, WORD{2}, note(440, 2), nullptr);
            std::this_thread::sleep_for(Millis{2'500});
        }
        const double heard = frequencyOf(first.device.takeHeard());
        check(std::abs(heard - 440) < 6,
              std::format("o som do computador toca no aparelho ({:.0f} Hz)", heard));
        session->setFeature(Feature::Playback, false);
        check(first.device.wait([&] { return !first.device.playing; }), "som desligado");
    }
    const auto allow = [&](Feature f) {
        session->setFeature(f, true);
        const bool asked = first.device.wait([&] {
            return std::ranges::find(first.device.snapshot.approvals, f) !=
                   first.device.snapshot.approvals.end();
        });
        first.device.engine().answerApproval(f, true);
        return asked &&
               eventually([&] { return of(first).features[index(f)].state == FeatureState::On; });
    };
    if (offered(Feature::Microphone) &&
        check(allow(Feature::Microphone), "o microfone liga depois da aprovação no aparelho")) {
        const Recorder recorder(win::virtualCable(1)->output);
        const double voice = frequencyOf(recorder.listen(2 * kSampleRate));
        check(std::abs(voice - 700) < 35,
              std::format("a voz do aparelho chega a um gravador comum ({:.0f} Hz)", voice));
    }
    if (offered(Feature::Camera) &&
        check(allow(Feature::Camera), "a câmera liga depois da aprovação no aparelho")) {
        double red = 0;
        eventually([&] { return (red = redness(abilities.camera.label)) > 200; }, 10'000);
        check(red > 200, std::format("um programa vê a câmera do aparelho ({:.0f})", red));
        session->setFeature(Feature::Camera, false);
        double off = 255;
        eventually([&] { return (off = redness(abilities.camera.label)) < 135; }, 5'000);
        check(off < 135, std::format("desligada, ela mostra o quadro neutro ({:.0f})", off));
    }

    // ---- Giro, saída da frente e tela desligada ----
    first.device.engine().touch(
        {{1, TouchPhase::Down, {400, 300}}, {2, TouchPhase::Down, {900, 700}}});
    check(eventually([&] { return windowReport(first.log.c_str()).pressed.size() == 2; }),
          "dois dedos encostam");
    const int configured = first.device.read([&] { return first.device.configured; });
    first.panel = first.panel.transposed();
    first.device.engine().setPanel(first.panel, 200);
    first.device.engine().setView(first.panel);
    check(first.device.wait([&] { return first.device.configured > configured; }),
          "o giro chega ao computador");
    check(beside(first, Side::Right, Align::Start, 1.25), "a tela girada continua no lugar");
    check(nothingStuck(first), "nenhum dedo fica preso no programa depois do giro");
    check(filled(first, 1.25) && flows(first), "a janela a ocupa inteira, em pé");
    const int upright = grid(first, 1.25);
    check(upright >= 99, std::format("em retrato, {} de 100 toques no ponto certo", upright));

    first.device.engine().setForeground(false);
    check(eventually(
              [&] { return of(first).features[index(Feature::Screen)].state != FeatureState::On; }),
          "o aplicativo sai da frente");
    first.device.engine().setForeground(true);
    check(eventually([&] { return first.state(Feature::Screen) == FeatureState::On; }, 8'000) &&
              flows(first),
          "volta, e a imagem com ele");

    first.device.engine().setFeature(Feature::Screen, false);
    check(eventually([] { return !win::displayOf(1).has_value(); }, 8'000),
          "desligada no aparelho, a tela some da área de trabalho");
    const int before = first.device.decodedFrames;
    first.device.engine().setFeature(Feature::Screen, true);
    check(eventually([&] { return first.device.decodedFrames > before; }, 15'000) &&
              beside(first, Side::Right, Align::Start, 1.25),
          "ligada de novo, volta ao mesmo lugar");
    check(windowReport("principal.log").landings.empty(), "nenhum toque chegou ao monitor");

    // ---- Duplicar e estender, como em Windows + P ----
    const auto topology = [](UINT32 wanted) {
        return ::SetDisplayConfig(0, nullptr, 0, nullptr, SDC_APPLY | wanted);
    };
    const auto twin = [] {
        const auto display = win::displayOf(1);
        return display ? win::narrow(display->twin) : std::string();
    };
    if (const LONG refused = topology(SDC_TOPOLOGY_CLONE); refused != ERROR_SUCCESS) {
        std::printf("        este Windows não duplica as telas (%ld)\n", refused);
    } else if (check(eventually([&] { return !twin().empty(); }, 5'000), "as telas se duplicam")) {
        printDisplays();
        check(eventually([&] { return of(first).mirrored; }, 8'000), "o computador percebe");
        check(flows(first), "a imagem continua chegando ao aparelho");
        const PointF middle{first.panel.width / 2.0, first.panel.height / 2.0};
        first.device.engine().touch({{1, TouchPhase::Down, middle}});
        std::this_thread::sleep_for(Millis{100});
        first.device.engine().touch({{1, TouchPhase::Up, middle}});
        check(eventually([] { return !windowReport("principal.log").landings.empty(); }),
              "e o toque chega ao monitor repetido");
        check(topology(SDC_TOPOLOGY_EXTEND) == ERROR_SUCCESS, "as telas se estendem");
        check(eventually([&] { return !of(first).mirrored; }, 8'000) &&
                  beside(first, Side::Right, Align::Start, 1.25) && flows(first),
              "a do aparelho volta ao lugar dela, com imagem");
    }
    closeWindows();

    // ---- Duas telas ----
    Phone second(2, kSecondPanel, 1'100);
    {
        // Mostra cada passo do Windows: o fim sozinho não diz quem mudou o principal, nem quando.
        const std::jthread watch(followDisplays);
        if (!check(pair(second, 20'000), "outro aparelho conecta com o primeiro em uso")) return 1;
        std::this_thread::sleep_for(Millis{2'000});
    }
    check(win::mainMonitor().has_value(), "e o monitor ainda é o principal");
    check(flows(first), "e o primeiro continua recebendo imagem");
    check(openOn(first) && openOn(second), "cada um tem a sua tela");
    const auto scaleOf = [](const Phone& phone) {
        const auto display = win::displayOf(phone.number);
        return display ? display->scale : 1.0;
    };
    check(filled(first, scaleOf(first)) && filled(second, scaleOf(second)), "e a sua janela");
    check(touchOn(first) && touchOn(second), "toque ligado nos dois");
    std::array<int, 2> hits{};
    {
        std::thread other([&] { hits[1] = grid(second, scaleOf(second)); });
        hits[0] = grid(first, scaleOf(first));
        other.join();
    }
    check(std::ranges::min(hits) >= 99,
          std::format("{} e {} de 100 toques, cada um na sua tela", hits[0], hits[1]));

    const HostMetrics metrics = of(first).metrics;
    std::printf("        latência %.1f ms, codificação %.1f ms, %.0f qps\n", metrics.latencyMs,
                metrics.encodeMs, metrics.screenFps);
    closeWindows();
    second.device.engine().disconnect();
    check(eventually([] { return !win::displayOf(2).has_value(); }, 8'000) && flows(first),
          "o segundo sai sem atrapalhar o primeiro");
    first.device.engine().disconnect();
    check(eventually([] { return !win::displayOf(1).has_value(); }, 8'000),
          "nenhuma tela de aparelho sobra");
    printDisplays();
    listener.reset();
    host.reset();
    return failures == 0 ? 0 : 1;
}
