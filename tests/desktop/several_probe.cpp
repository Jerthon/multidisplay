// Ensaio de vários aparelhos na área de trabalho isolada: dois ao mesmo tempo, cada um com a sua tela,
// o seu toque, o seu som, a sua voz e a sua câmera, sem que um atrapalhe o outro.
// Uso: several_probe [segundos]. Com o tempo, ele só mede: a imagem de cada um, com as duas telas em
// Full HD e em movimento, e o som, a voz e a câmera dos dois em uso contínuo.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <format>
#include <optional>
#include <span>
#include <string>
#include <thread>
#include <vector>

#include "md/host/engine.hpp"
#include "md/system/computer.hpp"
#include "measures.hpp"
#include "programs.hpp"
#include "touch_grid.hpp"

using namespace md;
using namespace md::test;

namespace {

// De proporções diferentes, para uma imagem trocada não passar por certa.
constexpr Size kFirstPanel{1280, 800};
constexpr Size kSecondPanel{1200, 800};
constexpr Size kMeasuredPanel{1920, 1080};

// O que cada aparelho tem de seu no computador. O número é o que o motor lhe dá, pela ordem.
struct Setup {
    int number;
    std::string log;
    std::string speakers;
    std::string microphone;
    std::string camera;
};
Setup setupOf(int number) {
    const std::string suffix = number == 1 ? "" : std::format(".{}", number);
    return {number, std::format("/dev/shm/janela-{}.log", number), "multidisplay.speakers" + suffix,
            "multidisplay.microphone" + suffix, "multidisplay.camera" + suffix};
}

struct Phone {
    Phone(int number, Size size, double voice)
        : device(*findDecoder(), size, voice), panel(size), setup(setupOf(number)) {}
    SimulatedDevice device;
    Size panel;
    const Setup setup;
};

// De quem é a voz gravada. As pausas ficam de fora: quem as mede é o modo com tempo.
double recorded(const std::string& path) {
    const std::vector<char> raw = readFile(path.c_str());
    std::vector<float> samples(raw.size() / sizeof(float));
    std::memcpy(samples.data(), raw.data(), samples.size() * sizeof(float));
    constexpr std::size_t kBlock = 480;
    std::vector<float> voiced;
    for (std::size_t at = 0; at + kBlock <= samples.size(); at += kBlock) {
        const auto block = std::span(samples).subspan(at, kBlock);
        if (std::ranges::any_of(block, [](float s) { return std::abs(s) > 0.05F; })) {
            voiced.insert(voiced.end(), block.begin(), block.end());
        }
    }
    return frequencyOf(voiced);
}

// Média do componente V do último quadro: 128 é cinza; vermelho passa de 200.
double redness(const std::string& node) {
    const std::string path = "/tmp/" + node + ".yuv";
    run(std::format("timeout 8 gst-launch-1.0 -q pipewiresrc target-object={} num-buffers=20 "
                    "! video/x-raw,format=YUY2,width=1280,height=720 ! filesink location={}",
                    node, path));
    const std::vector<char> data = readFile(path.c_str());
    constexpr std::size_t kFrame = 1280 * 720 * 2;
    if (data.size() < kFrame) return 0.0;
    double sum = 0.0;
    for (std::size_t i = data.size() - kFrame + 3; i < data.size(); i += 4) {
        sum += static_cast<unsigned char>(data[i]);
    }
    return sum / (kFrame / 4);
}

// Faz a mesma coisa com os dois ao mesmo tempo.
template <class F>
void together(std::array<Phone*, 2> phones, F&& action) {
    std::thread other([&] { action(*phones[1]); });
    action(*phones[0]);
    other.join();
}

} // namespace

int main(int argc, char** argv) {
    const int seconds = argc > 1 ? std::atoi(argv[1]) : 0;
    Computer computer;
    Observed seen;
    HostSnapshot snapshot;
    HostSettings saved;
    HostSettings settings;
    settings.displayName = "PC de ensaio";
    HostEngine host({*Identity::create(), "[]", [](const std::string&) { return true; }, settings,
                     [&](std::int32_t number) { return computer.platform(number); },
                     [&](const HostSettings& s) { seen.change([&] { saved = s; }); },
                     [&](const HostSnapshot& s) { seen.change([&] { snapshot = s; }); },
                     [](std::int32_t) {}});
    auto listener = TcpListener::open({"127.0.0.1", 0}, {}, [&](auto channel, const auto& peer) {
        host.accept({std::move(channel), RouteKind::Lan, "127.0.0.1", peer});
    });
    Phone first(1, seconds > 0 ? kMeasuredPanel : kFirstPanel, 700);
    Phone second(2, seconds > 0 ? kMeasuredPanel : kSecondPanel, 1'100);
    const std::array both{&first, &second};

    const auto of = [&](const Phone& phone) {
        return seen.read([&] {
            const auto found = std::ranges::find(snapshot.sessions, toHex(phone.device.id()),
                                                 &SessionSnapshot::deviceId);
            return found != snapshot.sessions.end() ? *found : SessionSnapshot{};
        });
    };
    const auto pictured = [&](Phone& phone, int before) {
        return eventually(
            [&] { return phone.device.decodedFrames > before && !of(phone).screenOutput.empty(); },
            15'000);
    };
    const auto pair = [&](Phone& phone) {
        host.openPairing(listener->endpoint());
        seen.wait([&] { return !snapshot.pairing.uri.empty(); });
        phone.device.engine().connect(
            *Invite::parse(seen.read([&] { return snapshot.pairing.uri; })));
        seen.wait([&] { return snapshot.pairing.asking; });
        host.answerPairing(true);
        return pictured(phone, 0);
    };
    // Parada, a tela ainda manda dez quadros por segundo. Menos que isso é imagem congelada.
    const auto flows = [](Phone& phone) {
        const int shown = phone.device.decodedFrames;
        return eventually([&] { return phone.device.decodedFrames >= shown + 5; }, 1'500);
    };
    const auto openWindow = [&](const Phone& phone) {
        return std::system(std::format("touch_window {} saida={} > {} 2>&1 &",
                                       seconds > 0 ? "movimento textura" : "interruptor",
                                       of(phone).screenOutput, phone.setup.log)
                               .c_str()) == 0;
    };
    const auto fills = [&](Phone& phone) {
        const std::string output = of(phone).screenOutput;
        if (onGnome() && !run("/src/tests/desktop/carry_window.sh " + output)) return false;
        return eventually(
            [&] {
                return windowReport(phone.setup.log.c_str()).home == output &&
                       phone.device.seesTestWindow(phone.panel);
            },
            8'000);
    };
    // Onde o sistema pôs a tela, contado do canto do monitor. Vem da janela de ensaio, que recebe a
    // posição do compositor.
    const auto placeOf = [&](const Phone& phone) {
        std::map<std::string, RectF> screens = windowReport(first.setup.log.c_str()).screens;
        const RectF ours = screens[of(phone).screenOutput];
        for (const Phone* each : both) screens.erase(of(*each).screenOutput);
        const RectF monitor = screens.size() == 1 ? screens.begin()->second : RectF{};
        return RectF{ours.x - monitor.x, ours.y - monitor.y, ours.width, ours.height};
    };
    const auto stands = [&](const Phone& phone, double x, double y) {
        const auto there = [&] {
            const RectF now = placeOf(phone);
            const double scale = of(phone).preferences.placement->scale;
            return std::abs(now.x - x) <= 1 && std::abs(now.y - y) <= 1 &&
                   std::abs(now.width - phone.panel.width / scale) <= 1;
        };
        if (eventually(there, 6'000)) return true;
        const RectF now = placeOf(phone);
        std::printf("        aparelho %d: %.0fx%.0f em %.0f,%.0f, e não em %.0f,%.0f\n",
                    phone.setup.number, now.width, now.height, now.x, now.y, x, y);
        return false;
    };
    constexpr Size kMonitor{1280, 720};

    // ---- As duas telas ----
    if (!check(pair(first), "o primeiro aparelho conecta e recebe imagem")) return 1;
    check(openWindow(first) && fills(first), "com uma janela na tela dele");
    if (!check(pair(second), "o segundo conecta com o primeiro em uso")) return 1;
    check(of(first).phase == HostPhase::Connected && flows(first),
          "e o primeiro continua recebendo imagem");
    check(of(first).screenOutput != of(second).screenOutput, "cada um tem a sua tela");
    check(openWindow(second) && fills(second) && fills(first), "e a sua janela");
    const auto on = [&](const Phone& phone, Feature f) {
        return of(phone).features[index(f)].state == FeatureState::On;
    };
    const auto allow = [&](Phone& phone, Feature f) {
        host.session(phone.device.id())->setFeature(f, true);
        phone.device.wait([&] {
            return std::ranges::find(phone.device.snapshot.approvals, f) !=
                   phone.device.snapshot.approvals.end();
        });
        phone.device.engine().answerApproval(f, true);
        return eventually([&] { return on(phone, f); });
    };
    if (seconds > 0) {
        std::array<GapMeter, 2> voices;
        std::array<std::optional<Programs>, 2> programs;
        for (std::size_t i = 0; i < both.size(); ++i) {
            Phone& phone = *both[i];
            host.session(phone.device.id())->setFeature(Feature::Playback, true);
            check(allow(phone, Feature::Microphone) && allow(phone, Feature::Camera) &&
                      eventually([&] { return on(phone, Feature::Playback); }),
                  "som, voz e câmera ligados");
            programs[i].emplace(i == 0 ? "" : ".2", seconds + 5, voices[i]);
        }
        std::this_thread::sleep_for(Millis{2'000});
        for (Phone* phone : both) {
            (void)phone->device.takeSightings();
            (void)phone->device.takeHeard();
        }
        const double cpu = cpuSeconds();
        std::this_thread::sleep_for(std::chrono::seconds{seconds});
        std::printf("        CPU %.0f%% de um núcleo (computador e aparelhos simulados juntos)\n",
                    (cpuSeconds() - cpu) / seconds * 100);
        for (Phone* phone : both) {
            const Sightings pictures = phone->device.takeSightings();
            const msg::QualityNotice quality = of(*phone).quality;
            const std::vector<double> intervals = pictureIntervals(pictures);
            std::printf("        aparelho %d: %.1f imagens por segundo, %dx%d a %d\n",
                        phone->setup.number, static_cast<double>(pictures.size()) / seconds,
                        quality.video.width, quality.video.height, quality.fps);
            report("intervalo entre imagens", intervals, "25");
            check(!intervals.empty() && std::ranges::max(intervals) < 1'000,
                  "a imagem dele nunca para por um segundo");
            GapMeter sound;
            sound.add(phone->device.takeHeard());
            const GapMeter& voice = voices[static_cast<std::size_t>(phone->setup.number - 1)];
            std::printf("        câmera: %.1f imagens por segundo\n", of(*phone).metrics.cameraFps);
            check(sound.heard() && sound.longestMs() <= kLongestGapMs,
                  std::format("som contínuo nele (maior falha {:.0f} ms;{})", sound.longestMs(),
                              sound.gaps()));
            check(voice.heard() && voice.longestMs() <= kLongestGapMs,
                  std::format("voz contínua no computador (maior falha {:.0f} ms;{})",
                              voice.longestMs(), voice.gaps()));
        }
        for (auto& each : programs) each.reset();
        listener.reset();
        return failures == 0 ? 0 : 1;
    }
    const double width = placeOf(first).width;
    check(stands(first, kMonitor.width, 0) && stands(second, kMonitor.width + width, 0),
          "a primeira à direita do monitor, e a segunda à direita dela");
    // Como o lugar de uma se refere à outra.
    const std::string alias = of(first).abilities.screen;

    // ---- Dedos nas duas ao mesmo tempo ----
    for (const Phone* phone : both)
        host.session(phone->device.id())->setFeature(Feature::Touch, true);
    for (Phone* phone : both) {
        check(phone->device.wait(
                  [&] { return phone->device.state(Feature::Touch) == FeatureState::On; }),
              "toque ligado");
    }
    std::array<int, 2> hits{};
    const auto touchAll = [&] {
        together(both, [&](Phone& phone) {
            hits[static_cast<std::size_t>(phone.setup.number - 1)] =
                touchGrid(phone.device, phone.panel, of(phone).preferences.placement->scale,
                          phone.setup.log.c_str());
        });
        return std::ranges::min(hits) >= 99;
    };
    bool landed = touchAll();
    check(landed, std::format("{} e {} de 100 toques, cada um na sua tela", hits[0], hits[1]));

    // ---- Mover, encostar uma na outra e girar ----
    const auto move = [&](const Phone& phone, Placement place) {
        host.session(phone.device.id())->arrange(std::move(place));
    };
    const Size& a = first.panel;
    const Size& b = second.panel;
    move(first, {1.0, Spot{Side::Left, Align::Center}});
    check(stands(first, -a.width, (kMonitor.height - a.height) / 2.0) &&
              stands(second, kMonitor.width, 0),
          "a primeira vai para a esquerda, e a segunda fecha o vão");
    check(seen.wait([&] {
        const auto kept = saved.devices.find(toHex(second.device.id()));
        return kept != saved.devices.end() && kept->second.placement &&
               kept->second.placement->spot && !kept->second.placement->spot->neighbor.empty() &&
               kept->second.placement->spot->neighbor != alias;
    }),
          "e o lugar novo da segunda fica guardado, sem depender da primeira");
    move(second, {1.0, Spot{Side::Below, Align::Center, 0, alias}});
    const auto belowFirst = [&] {
        const double top = (kMonitor.height - a.height) / 2.0;
        return stands(first, -a.width, top) &&
               stands(second, -a.width + (a.width - b.width) / 2.0, top + a.height);
    };
    check(belowFirst(), "a segunda encosta embaixo da primeira");
    check(fills(first) && fills(second) && flows(first) && flows(second),
          "janelas e imagens continuam nas duas");
    landed = touchAll();
    check(landed, std::format("{} e {} de 100 toques nos lugares novos", hits[0], hits[1]));
    const auto rotate = [&](Size panel) {
        first.panel = panel;
        first.device.engine().setPanel(panel, 200);
        first.device.engine().setView(panel);
    };
    rotate(kFirstPanel.transposed());
    check(belowFirst(), "a primeira gira, e a segunda continua encostada embaixo dela");
    check(flows(first) && flows(second), "com imagem nas duas");
    rotate(kFirstPanel);
    check(belowFirst() && fills(first) && fills(second), "e de volta");

    // ---- Som, voz e câmera de cada um ----
    for (const Phone* phone : both) {
        host.session(phone->device.id())->setFeature(Feature::Playback, true);
    }
    for (Phone* phone : both) phone->device.wait([&] { return phone->device.playing; });
    for (const Phone* phone : both) {
        run(std::format(
            "gst-launch-1.0 -q audiotestsrc num-buffers=80 freq={} volume=0.5 "
            "! audio/x-raw,rate=48000,channels=2 ! wavenc ! filesink location=/tmp/{}.wav",
            phone->setup.number * 440, phone->setup.speakers));
    }
    std::this_thread::sleep_for(Millis{300});
    for (Phone* phone : both) (void)phone->device.takeHeard();
    together(both, [](const Phone& phone) {
        run(std::format("timeout 8 pw-play --target {0} /tmp/{0}.wav", phone.setup.speakers));
    });
    for (Phone* phone : both) {
        const double tone = frequencyOf(phone->device.takeHeard());
        check(std::abs(tone - phone->setup.number * 440) < 12,
              std::format("o aparelho {} ouve só o som mandado para ele ({:.0f} Hz)",
                          phone->setup.number, tone));
    }
    for (Phone* phone : both) {
        for (const Feature f : {Feature::Microphone, Feature::Camera}) {
            check(allow(*phone, f), "sensor ligado depois da aprovação");
        }
    }
    together(both, [](const Phone& phone) {
        run(std::format("timeout 2 pw-record --target {0} --rate 48000 --channels 1 --format f32 "
                        "--raw /tmp/{0}.raw",
                        phone.setup.microphone));
    });
    const double voice = recorded("/tmp/" + first.setup.microphone + ".raw");
    const double otherVoice = recorded("/tmp/" + second.setup.microphone + ".raw");
    check(std::abs(voice - 700) < 35 && std::abs(otherVoice - 1'100) < 55,
          std::format("cada microfone traz a voz do seu aparelho ({:.0f} e {:.0f} Hz)", voice,
                      otherVoice));
    std::array<double, 2> red{};
    const auto film = [&] {
        together(both, [&](const Phone& phone) {
            red[static_cast<std::size_t>(phone.setup.number - 1)] = redness(phone.setup.camera);
        });
    };
    film();
    check(red[0] > 200 && red[1] > 200, "dois programas veem as duas câmeras ao mesmo tempo");
    host.session(first.device.id())->setFeature(Feature::Camera, false);
    eventually([&] { return !on(first, Feature::Camera); });
    film();
    check(red[0] < 135 && red[1] > 200, "desligar a câmera de um não mexe na do outro");
    host.stopSharing();
    check(eventually([&] {
              return std::ranges::none_of(both, [&](const Phone* phone) {
                  return on(*phone, Feature::Touch) || on(*phone, Feature::Microphone) ||
                         on(*phone, Feature::Camera);
              });
          }),
          "parar o compartilhamento vale para os dois");

    // ---- Um sai e volta ----
    first.device.engine().disconnect();
    check(eventually([&] { return of(first).phase == HostPhase::Idle; }) && flows(second),
          "o primeiro sai, e o segundo continua recebendo imagem");
    check(stands(second, (kMonitor.width - b.width) / 2.0, kMonitor.height),
          "sem a primeira, a segunda encosta no monitor");
    check(fills(second) && of(second).phase == HostPhase::Connected, "com a janela dela");
    const int before = first.device.decodedFrames;
    first.device.engine().connect(listener->endpoint(), false);
    check(pictured(first, before), "o primeiro volta sem parear de novo");
    check(belowFirst(), "e as duas voltam aos lugares escolhidos");
    check(flows(first) && flows(second), "com imagem nas duas");

    together(both, [](Phone& phone) { phone.device.engine().disconnect(); });
    check(eventually([&] {
              return std::ranges::all_of(
                  both, [&](const Phone* phone) { return of(*phone).phase == HostPhase::Idle; });
          }),
          "os dois saem ao mesmo tempo");
    check(eventually([] { return !secondScreenExists(); }, 4'000), "nenhuma tela virtual sobra");
    check(!run("pw-cli ls Node | grep multidisplay"), "nenhum dispositivo virtual sobra");
    listener.reset();
    return failures == 0 ? 0 : 1;
}
