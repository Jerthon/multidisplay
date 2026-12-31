// Ensaio de ponta a ponta na área de trabalho isolada: motor do PC e recursos reais do Linux de um
// lado, um aparelho simulado do outro, ligados por TCP, TLS e WebRTC.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <format>
#include <string>

#include "md/core/log.hpp"
#include "md/host/engine.hpp"
#include "md/system/computer.hpp"
#include "probe.hpp"
#include "touch_grid.hpp"

using namespace md;
using namespace md::test;

namespace {

// A tela virtual encostada na principal, no ponto pedido e com o tamanho lógico da escala. A posição
// vem da janela de ensaio, que a recebe do compositor, e não de quem fez o pedido.
bool beside(Side side, Align align, double scale, Size panel = SimulatedDevice::kPanel) {
    const WindowReport report = windowReport();
    if (report.screens.size() != 2) return false;
    const RectF& ours = report.screens.at("segunda");
    const RectF& main = report.screens.at("principal");
    const auto near = [](double a, double b) { return std::abs(a - b) <= 1.0; };
    if (!near(ours.width, panel.width / scale) || !near(ours.height, panel.height / scale))
        return false;
    // Ao longo da borda, a distância entre os dois começos, que é a sobra toda, metade dela ou nada.
    const bool sideways = side == Side::Right || side == Side::Left;
    const double offset = sideways ? ours.y - main.y : ours.x - main.x;
    const double spare = sideways ? main.height - ours.height : main.width - ours.width;
    if (!near(offset, spare * static_cast<int>(align) / 2)) return false;
    switch (side) {
    case Side::Right: return near(ours.x, main.x + main.width);
    case Side::Left: return near(ours.x + ours.width, main.x);
    case Side::Above: return near(ours.y + ours.height, main.y);
    case Side::Below: return near(ours.y, main.y + main.height);
    }
    return false;
}

} // namespace

int main() {
    Computer computer;
    const HostAbilities abilities = computer.platform(1)->abilities();
    check(std::ranges::all_of(abilities.available, [](bool b) { return b; }),
          "o computador oferece as cinco funções");

    Observed seen;
    SessionSnapshot snapshot;
    PairingView pairing;
    HostSettings settings;
    settings.displayName = "PC de ensaio";
    auto host = std::make_unique<HostEngine>(HostEngine::Config{
        *Identity::create(), "[]", [](const std::string&) { return true; }, settings,
        [&](std::int32_t number) { return computer.platform(number); }, [](const HostSettings&) {},
        [&](const HostSnapshot& s) {
            seen.change([&] {
                pairing = s.pairing;
                if (!s.sessions.empty()) snapshot = s.sessions.front();
            });
        },
        [](std::int32_t) {}});
    const auto on = [&](Feature f) {
        return snapshot.features[index(f)].state == FeatureState::On;
    };
    auto listener = TcpListener::open({"127.0.0.1", 0}, {}, [&](auto channel, const auto& peer) {
        host->accept({std::move(channel), RouteKind::Lan, "127.0.0.1", peer});
    });
    auto phone = std::make_unique<SimulatedDevice>(*findDecoder());

    host->openPairing(listener->endpoint());
    seen.wait([&] { return !pairing.uri.empty(); });
    phone->engine().connect(*Invite::parse(seen.read([&] { return pairing.uri; })));
    check(seen.wait([&] { return pairing.asking; }), "o computador pergunta pelo aparelho");
    host->answerPairing(true);
    check(seen.wait([&] { return snapshot.phase == HostPhase::Connected; }), "sessão aberta");
    if (!check(eventually([&] { return phone->decodedFrames > 0; }, 10'000),
               "a primeira imagem chega ao aparelho")) {
        return 1;
    }
    const auto session = host->session(phone->id());
    check(seen.read([&] { return snapshot.touchGranted; }), "toque concedido junto com a tela");
    // Uma janela em cada tela, abertas uma vez só, como os programas da pessoa: a da principal
    // prova que nenhum toque escapa, e a da segunda, que nada fica preso nela quando a tela muda.
    if (std::system("touch_window principal > /tmp/principal.log 2>&1 &") != 0) return 1;
    const std::string launch = std::format("touch_window > {} 2>&1 &", kWindowLog);
    if (std::system(launch.c_str()) != 0) return 1;
    const auto windowFills = [&](double scale, Size panel = SimulatedDevice::kPanel) {
        if (onGnome() && !run("/src/tests/desktop/carry_window.sh")) return false;
        const bool fills = eventually(
            [&] {
                const WindowReport report = windowReport();
                return report.home == "segunda" &&
                       std::abs(report.size.width - panel.width / scale) <= 1 &&
                       std::abs(report.size.height - panel.height / scale) <= 1 &&
                       phone->seesTestWindow(panel);
            },
            8'000);
        // A janela avisa quando desenha; o ambiente ainda leva alguns quadros para exibi-la.
        std::this_thread::sleep_for(Millis{300});
        return fills;
    };
    // Parada, a tela ainda manda dez quadros por segundo. Menos que isso é imagem congelada.
    const auto pictureFlows = [&] {
        const int shown = phone->decodedFrames;
        return eventually([&] { return phone->decodedFrames >= shown + 5; }, 1'500);
    };
    // Um dedo esquecido estragaria todos os toques seguintes no programa.
    const auto nothingStuck = [] {
        return eventually([] { return windowReport().pressed.empty(); }, 1'000);
    };
    check(windowFills(1.25), "a janela aberta na tela virtual aparece no aparelho");
    check(beside(Side::Right, Align::Start, 1.25),
          "a tela nova fica à direita, na escala sugerida para o aparelho");

    session->setFeature(Feature::Touch, true);
    check(phone->wait([&] { return phone->state(Feature::Touch) == FeatureState::On; }),
          "toque ligado pelo computador");
    // Posições, escalas e precisão do toque (T02 e T03 do PRD).
    struct Arrangement {
        Side side;
        Align align;
        double scale;
        const char* name;
    };
    constexpr std::array<Arrangement, 4> kArrangements{
        {{Side::Left, Align::Center, 1.25, "à esquerda, centralizada, em 125%"},
         {Side::Above, Align::End, 1.5, "acima, alinhada à direita, em 150%"},
         {Side::Below, Align::Center, 2.0, "abaixo, centralizada, em 200%"},
         {Side::Right, Align::Start, 1.0, "à direita, alinhada em cima, em 100%"}}};
    for (const Arrangement& wanted : kArrangements) {
        // Um dedo encosta no instante em que a tela muda de lugar e só sai depois.
        const std::size_t landed = windowReport().landings.size();
        phone->engine().touch({{1, TouchPhase::Down, {500, 400}}});
        check(eventually([&] { return windowReport().landings.size() > landed; }),
              "um dedo encosta");
        session->arrange({wanted.scale, Spot{wanted.side, wanted.align}});
        if (!check(
                eventually([&] { return beside(wanted.side, wanted.align, wanted.scale); }, 5'000),
                std::format("tela {}", wanted.name))) {
            for (const auto& [name, area] : windowReport().screens) {
                std::printf("        %s %.0fx%.0f em %.0f,%.0f\n", name.c_str(), area.width,
                            area.height, area.x, area.y);
            }
        }
        phone->engine().touch({{1, TouchPhase::Up, {500, 400}}});
        check(nothingStuck(), "nenhum dedo fica preso no programa");
        check(windowFills(wanted.scale), "a janela a ocupa inteira, no tamanho novo");
        check(pictureFlows(), "a imagem continua chegando ao aparelho");
        const int hits = touchGrid(*phone, SimulatedDevice::kPanel, wanted.scale);
        check(hits >= 99, std::format("{} de 100 toques no ponto certo", hits));
    }
    check(phone->read([&] { return phone->screen.display == SimulatedDevice::kPanel; }),
          "a escala não altera a resolução enviada");

    session->setFeature(Feature::Playback, true);
    check(phone->wait([&] { return phone->playing; }), "som ligado");
    run("gst-launch-1.0 -q audiotestsrc num-buffers=80 freq=440 volume=0.5 "
        "! audio/x-raw,rate=48000,channels=2 ! wavenc ! filesink location=/tmp/tone.wav");
    std::this_thread::sleep_for(Millis{300});
    (void)phone->takeHeard();
    run("timeout 8 pw-play --target multidisplay.speakers /tmp/tone.wav");
    const std::vector<float> heard = phone->takeHeard();
    const double tone = frequencyOf(heard);
    std::printf("        %.1f Hz, %zu amostras, %llu blocos disfarçados\n", tone, heard.size(),
                static_cast<unsigned long long>(phone->engine().playback().stats().concealed));
    check(std::abs(tone - 440) < 6, "o som do computador toca no aparelho");

    for (const Feature f : {Feature::Microphone, Feature::Camera}) {
        session->setFeature(f, true);
        check(phone->wait([&] {
            return std::ranges::find(phone->snapshot.approvals, f) !=
                   phone->snapshot.approvals.end();
        }),
              "o aparelho pergunta antes de ligar o sensor");
        phone->engine().answerApproval(f, true);
        check(seen.wait([&] { return on(f); }), "sensor ligado depois da aprovação");
    }
    run("timeout 2 pw-record --target multidisplay.microphone --rate 48000 --channels 1 "
        "--format f32 --raw /tmp/voice.raw");
    {
        const std::vector<char> raw = readFile("/tmp/voice.raw");
        std::vector<float> samples(raw.size() / sizeof(float));
        std::memcpy(samples.data(), raw.data(), samples.size() * sizeof(float));
        const double voice = frequencyOf(samples);
        std::printf("        %.1f Hz\n", voice);
        // Uma lacuna curta já desloca a conta; quem mede as lacunas é o endurance_probe.
        check(std::abs(voice - 700) < 35, "a voz do aparelho chega a um gravador comum");
    }
    // Média do componente V: 128 é cinza; vermelho passa de 200.
    const auto redness = [&](const char* path) {
        run(std::string("timeout 8 gst-launch-1.0 -q pipewiresrc target-object=multidisplay.camera "
                        "num-buffers=20 ! video/x-raw,format=YUY2,width=1280,height=720 "
                        "! filesink location=") +
            path);
        const std::vector<char> data = readFile(path);
        constexpr std::size_t kFrame = 1280 * 720 * 2;
        if (data.size() < kFrame) return 0.0;
        double sum = 0.0;
        for (std::size_t i = data.size() - kFrame + 3; i < data.size(); i += 4) {
            sum += static_cast<unsigned char>(data[i]);
        }
        return sum / (kFrame / 4);
    };
    check(redness("/tmp/red.yuv") > 200, "um programa vê a câmera do aparelho");
    session->stopSharing();
    check(phone->wait([&] { return !phone->recording && !phone->plan; }),
          "\"Parar compartilhamento\" fecha voz e câmera");
    check(redness("/tmp/off.yuv") < 135, "câmera desligada mostra o quadro neutro");

    // Girar no meio de um gesto de dois dedos: a geometria muda sem recriar a tela e nenhum contato
    // fica preso. Um dedo esquecido faria os toques seguintes deixarem de começar um gesto novo. À
    // esquerda, o giro também exige mover as telas para não sobrar um vão entre elas.
    session->arrange({1.5, Spot{Side::Left, Align::End}});
    check(eventually([] { return beside(Side::Left, Align::End, 1.5); }, 5'000),
          "de novo à esquerda, alinhada embaixo, em 150%");
    check(windowFills(1.5) && pictureFlows(), "com a janela e a imagem no lugar");
    session->setFeature(Feature::Touch, true);
    check(phone->wait([&] { return phone->state(Feature::Touch) == FeatureState::On; }),
          "toque religado depois de parar o compartilhamento");
    phone->engine().touch({{1, TouchPhase::Down, {400, 300}}, {2, TouchPhase::Down, {900, 700}}});
    check(eventually([] { return windowReport().pressed.size() == 2; }), "dois dedos encostam");
    for (int step = 1; step <= 5; ++step) {
        std::this_thread::sleep_for(Millis{16});
        phone->engine().touch({{1, TouchPhase::Move, {400.0 - 20 * step, 300}},
                               {2, TouchPhase::Move, {900.0 + 20 * step, 700}}});
    }
    const int configured = phone->configured;
    constexpr Size kPortrait{1200, 1920};
    phone->engine().setPanel(kPortrait, 200);
    phone->engine().setView(kPortrait);
    check(phone->wait([&] { return phone->configured > configured; }),
          "o giro chega ao computador");
    const int shown = phone->decodedFrames;
    check(eventually([&] { return phone->decodedFrames > shown; }, 6'000), "imagem em retrato");
    check(phone->read([&] { return phone->screen.display == kPortrait; }),
          "tela virtual em retrato");
    check(eventually([&] { return beside(Side::Left, Align::End, 1.5, kPortrait); }, 5'000),
          "a tela girada continua à esquerda e alinhada embaixo, em 150%");
    check(nothingStuck(), "nenhum dedo fica preso no programa depois do giro");
    check(windowFills(1.5, kPortrait), "a janela a ocupa inteira, em pé");
    check(pictureFlows(), "a imagem continua chegando em pé");
    const int hits = touchGrid(*phone, kPortrait, 1.5);
    check(hits >= 99, std::format("em retrato, {} de 100 toques no ponto certo", hits));
    check(windowReport("/tmp/principal.log").landings.empty(),
          "nenhum toque chegou à tela principal");

    const auto metrics = seen.read([&] { return snapshot.metrics; });
    std::printf("        latência %.1f ms, codificação %.1f ms, %.0f qps\n", metrics.latencyMs,
                metrics.encodeMs, metrics.screenFps);
    // Fora da frente, o aplicativo deixa a saída reservada, com as janelas. O lugar escolhido nesse
    // tempo vale quando ele volta.
    const auto leaveAndReturn = [&](auto&& meanwhile) {
        phone->engine().setForeground(false);
        const bool paused = seen.wait([&] { return !on(Feature::Screen); });
        std::this_thread::sleep_for(Millis{500});
        meanwhile();
        const int last = phone->decodedFrames;
        phone->engine().setForeground(true);
        return paused && eventually([&] { return phone->decodedFrames > last; }, 6'000);
    };
    check(leaveAndReturn([] {}), "o aplicativo sai da frente, volta, e a imagem com ele");
    check(eventually([&] { return beside(Side::Left, Align::End, 1.5, kPortrait); }, 5'000),
          "a tela continua onde estava");
    check(leaveAndReturn([&] { session->arrange({1.25, Spot{Side::Above, Align::Center}}); }),
          "a pessoa muda a tela de lugar enquanto o aplicativo está fora");
    const auto chosenPlace = [&] { return beside(Side::Above, Align::Center, 1.25, kPortrait); };
    check(eventually(chosenPlace, 5'000), "e encontra o lugar escolhido na volta");

    check(phone->wait([&] { return phone->state(Feature::Touch) == FeatureState::On; }) &&
              windowFills(1.25, kPortrait),
          "o toque volta sozinho, com a janela na segunda tela");
    phone->engine().touch({{1, TouchPhase::Down, {500, 400}}});
    check(eventually([] { return !windowReport().pressed.empty(); }),
          "um dedo encosta quando a tela é desligada no aparelho");
    phone->engine().setFeature(Feature::Screen, false);
    check(nothingStuck(), "e não fica preso no programa");
    const auto screenGone = [] { return eventually([] { return !secondScreenExists(); }, 4'000); };
    check(screenGone(), "a tela virtual some da área de trabalho");
    check(eventually(
              [] {
                  const WindowReport report = windowReport();
                  return report.home == "principal" && report.size.width == 1280;
              },
              4'000),
          "a janela volta para a tela principal");
    const int last = phone->decodedFrames;
    phone->engine().setFeature(Feature::Screen, true);
    check(eventually([&] { return phone->decodedFrames > last; }, 10'000) &&
              eventually(chosenPlace, 5'000),
          "ligada de novo no aparelho, volta ao mesmo lugar");

    phone->engine().disconnect();
    check(seen.wait([&] { return snapshot.phase == HostPhase::Idle; }), "sessão encerrada");
    check(screenGone(), "nenhuma tela virtual sobra");
    check(!run("pw-cli ls Node | grep multidisplay"), "nenhum dispositivo virtual sobra");
    phone.reset();
    listener.reset();
    host.reset();
    return failures == 0 ? 0 : 1;
}
