// Ensaio de viabilidade: cria a saída virtual, captura, codifica, decodifica e toca nela.
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <mutex>
#include <optional>
#include <string>
#include <utility>

#include "granted_screen.hpp"
#include "md/core/log.hpp"
#include "md/linux/pipewire_nodes.hpp"
#include "md/linux/screen_touch.hpp"
#include "md/linux/video.hpp"
#include "md/media/h264.hpp"
#include "probe.hpp"
#include "stall_meter.hpp"

using namespace md;
using namespace md::test;

namespace {

// Descritores abertos por este processo, para flagrar vazamentos entre capturas.
std::ptrdiff_t openDescriptors() {
    return std::distance(std::filesystem::directory_iterator("/proc/self/fd"), {});
}

// Congela ou solta o portal do sistema, que continua no barramento sem responder.
bool freezePortal(bool frozen) {
    const std::string signal = frozen ? "-STOP" : "-CONT";
    return std::system(("pkill " + signal + " -f '/xdg-desktop-portal$'").c_str()) == 0;
}

// Os parâmetros do vídeo. O perfil é o primeiro byte depois do cabeçalho.
Bytes parametersOf(BytesView accessUnit) {
    Bytes parameters(2);
    h264::forEachNal(accessUnit, [&](BytesView nal) {
        if (h264::nalType(nal[0]) == h264::kSps) parameters.assign(nal.begin(), nal.end());
    });
    return parameters;
}

} // namespace

int main() {
    const PortalSupport support = queryPortal(Micros{10'000'000}).value_or(PortalSupport{});
    check(support.virtualScreen, "portal oferece saída virtual");
    check(support.touch, "portal oferece toque");

    GrantedScreen screen(true);
    auto& grant = screen.grant;
    if (!check(grant.has_value(), "saída virtual concedida")) return 1;
    check(grant->eis.valid(), "canal de toque concedido");

    const auto codec = findEncoder();
    const auto decoder = findDecoder();
    check(codec.has_value() && decoder.has_value(), "codecs de H.264 disponíveis");
    if (!codec || !decoder) return 1;
    std::printf("        codificador: %s\n", codec->label.c_str());

    // O decodificador da câmera serve para conferir a imagem que sairia para o aparelho.
    constexpr Size kDisplay{1600, 1000};
    constexpr Size kCheck{160, 100};
    std::mutex mutex;
    std::vector<std::uint8_t> decoded;
    const auto verify = CameraDecoder::start(
        *decoder, kCheck,
        [&](std::span<const std::uint8_t> f) {
            const std::lock_guard lock(mutex);
            decoded.assign(f.begin(), f.end());
        },
        [] {});
    std::atomic<int> frames{0};
    std::atomic<int> keyframes{0};
    Bytes parameters(2);
    std::atomic<std::size_t> bytes{0};
    std::atomic<long> latencyUs{0};
    std::atomic<bool> dismissed{false};
    ScreenEncoding encoding{kDisplay, kDisplay, 60, 12'000'000};
    const auto open = [&](const std::string& source) {
        return ScreenEncoder::start(source, *codec, encoding,
                                    {.frame =
                                         [&](Bytes&& data, Micros captured, bool keyframe) {
                                             if (keyframe) {
                                                 const std::lock_guard lock(mutex);
                                                 parameters = parametersOf(data);
                                             }
                                             bytes += data.size();
                                             latencyUs =
                                                 (SteadyClock::instance().now() - captured).count();
                                             verify->push(data);
                                             ++frames;
                                             keyframes += keyframe ? 1 : 0;
                                         },
                                     .congested = [] { return false; },
                                     .failed = [] { std::puts("pipeline falhou"); },
                                     .dismissed = [&] { return dismissed.load(); }});
    };
    auto encoder = open(screen.source);
    check(encoder != nullptr, "pipeline de captura criado");
    check(eventually([&] { return frames > 0; }, 6'000), "primeiro quadro codificado");
    check(keyframes == 1, "primeiro quadro é de referência");
    const auto current = [&] {
        const std::lock_guard lock(mutex);
        return parameters;
    };
    const Bytes original = current();
    check(original[1] == 66, "o vídeo sai no perfil Baseline, como o protocolo promete");

    std::atomic<bool> ready{false};
    const auto touch =
        ScreenTouch::open(std::move(grant->eis), grant->mappingId, [&](bool r) { ready = r; });
    check(eventually([&] { return ready.load(); }, 4'000), "região de toque da saída virtual");
    if (const auto region = touch->region()) {
        std::printf("        região: %.0fx%.0f em %.0f,%.0f\n", region->width, region->height,
                    region->x, region->y);
        check(region->width == kDisplay.width && region->height == kDisplay.height,
              "a saída assumiu o tamanho pedido");
    }

    // Outra aplicação ocupa a tela virtual; os toques têm de chegar a ela.
    const std::string launch = std::format("touch_window > {} 2>&1 &", kWindowLog);
    if (std::system(launch.c_str()) != 0) return 1;
    const auto colorAt = [&](int x, int y) {
        const std::lock_guard lock(mutex);
        const auto w = static_cast<std::size_t>(kCheck.width);
        const auto h = static_cast<std::size_t>(kCheck.height);
        if (decoded.size() < w * h * 3 / 2) return std::array<int, 3>{0, 0, 0};
        const std::size_t c =
            static_cast<std::size_t>(y / 2) * (w / 2) + static_cast<std::size_t>(x / 2);
        return std::array<int, 3>{
            decoded[static_cast<std::size_t>(y) * w + static_cast<std::size_t>(x)],
            decoded[w * h + c], decoded[w * h * 5 / 4 + c]};
    };
    const auto window = [&] {
        const auto red = colorAt(40, 25);
        const auto green = colorAt(120, 25);
        const auto blue = colorAt(40, 75);
        return red[2] > 180 && red[1] < 128 && green[1] < 100 && green[2] < 100 && blue[1] > 180;
    };
    // No GNOME ela nasce na tela principal e é levada para a outra.
    check(eventually(window, 8'000),
          "a janela aparece na imagem transmitida, com cores e posições certas");

    touch->down(0, {0.25, 0.25});
    touch->down(1, {0.75, 0.75});
    touch->frame();
    std::this_thread::sleep_for(Millis{50});
    touch->move(0, {0.30, 0.25});
    touch->frame();
    std::this_thread::sleep_for(Millis{50});
    touch->up(0);
    touch->frame();
    touch->cancel(1);
    touch->frame();
    std::this_thread::sleep_for(Millis{400});

    // Parâmetros novos obrigam o aparelho a refazer a memória do decodificador, e há quem trave.
    encoder->setBitrate(9'000'000);
    encoder->setBitrate(15'000'000);
    const int before = keyframes;
    encoder->forceKeyframe();
    check(eventually([&] { return keyframes > before; }, 1'500), "quadro de referência sob pedido");
    check(current() == original, "mudar a taxa não muda os parâmetros do vídeo");
    StallMeter stalls;
    const Micros asked = SteadyClock::instance().now();
    encoder->setVideo({1200, 750}, 30);
    encoder->setBitrate(4'000'000);
    const int resized = keyframes;
    const auto rescaled = [&] { return keyframes > resized; };
    if (!check(eventually(rescaled, 1'500), "mudança de escala sem recriar a tela")) {
        const bool late = eventually(rescaled, 10'000);
        const Stall stall = stalls.take();
        std::printf("        %s em %.0f ms; espera por processador %.0f, disco %.0f e memória "
                    "%.0f ms\n",
                    late ? "chegou" : "nada",
                    static_cast<double>((SteadyClock::instance().now() - asked).count()) / 1000.0,
                    stall.cpu, stall.disk, stall.memory);
    }
    for (int i = 0; i < 20; ++i) {
        encoder->setVideo(i % 2 == 0 ? kDisplay : Size{1200, 750}, 60);
        std::this_thread::sleep_for(Millis{60});
    }
    const Micros stopping = SteadyClock::instance().now();
    std::printf("        quadros=%d bytes=%zu latência=%.1f ms codificação p50=%.1f p95=%.1f ms\n",
                frames.load(), bytes.load(), static_cast<double>(latencyUs) / 1000.0,
                encoder->encodeMs().percentiles().p50, encoder->encodeMs().percentiles().p95);

    // Girar o aparelho troca a captura, mas a saída e as janelas dela continuam no lugar.
    encoder.reset();
    check(SteadyClock::instance().now() - stopping < Micros{2'000'000},
          "a captura para sem demora");
    std::this_thread::sleep_for(Millis{500});
    check(touch->region().has_value(), "a saída continua existindo sem captura");
    const auto descriptors = openDescriptors();
    encoding.display = encoding.video = {1000, 1600};
    for (int turn = 0; turn < 3; ++turn) {
        encoder.reset();
        frames = 0;
        encoder = open(screen.source);
        eventually([&] { return frames > 0; }, 4'000);
    }
    check(frames > 0, "a captura recomeça em retrato");
    eventually([&] { return touch->region() && touch->region()->height == 1600; }, 2'000);
    if (const auto region = touch->region()) {
        std::printf("        região: %.0fx%.0f em %.0f,%.0f\n", region->width, region->height,
                    region->x, region->y);
        check(region->width == 1000 && region->height == 1600,
              "o toque acompanha a nova geometria");
    }
    encoder.reset();
    check(openDescriptors() <= descriptors, "nenhum descritor vaza entre capturas");

    // O PipeWire de dentro do GStreamer pergunta coisas ao portal e espera por ele para fechar.
    auto elapsed = [since = Micros{}]() mutable {
        const Micros now = SteadyClock::instance().now();
        return now - std::exchange(since, now);
    };
    check(freezePortal(true), "portal travado");
    frames = 0;
    encoder = open(screen.source);
    check(eventually([&] { return frames > 0; }, 4'000), "a captura abre com o portal travado");
    elapsed();
    dismissed = true;
    encoder.reset();
    check(elapsed() < Micros{2'000'000}, "dispensar a captura não espera por um portal travado");
    dismissed = false;
    check(freezePortal(false), "portal de volta");
    check(eventually([&] { return openDescriptors() <= descriptors; }, 4'000),
          "a captura que ficou para trás termina sozinha");
    check(!screen.revoked, "sessão do portal permaneceu ativa");

    // O ambiente pode desfazer a saída no instante em que a captura abre. Com outra fonte de vídeo
    // por perto, como uma webcam, o PipeWire a poria no lugar.
    const auto host = PipeWireHost::connect();
    const auto webcam = VirtualCamera::create(host, {"Webcam", "multidisplay.webcam"});
    encoding.display = encoding.video = VirtualCamera::kSize;
    const std::string gone = "999999";
    frames = 0;
    Micros longest{0};
    for (int i = 0; i < 5; ++i) {
        elapsed();
        encoder = open(gone);
        encoder.reset();
        longest = std::max(longest, elapsed());
    }
    std::printf("        maior demora: %.1f s\n", static_cast<double>(longest.count()) / 1e6);
    check(longest < Micros{3'000'000}, "a captura de uma saída que não existe desiste logo");
    encoder = open(gone);
    check(!eventually([&] { return frames > 0; }, 1'500),
          "a webcam nunca aparece no lugar da saída que sumiu");
    return failures == 0 ? 0 : 1;
}
