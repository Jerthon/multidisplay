// Nitidez do texto (parte de T07): a tela virtual rola de uma página de letras miúdas até outra e
// volta de uma vez. Cada imagem decodificada é comparada, ponto a ponto, com o que foi desenhado.
// Uso: text_probe [megabits por segundo] [slides]; o padrão é a taxa que o produto usa na rede. Com
// `slides`, as páginas só trocam: sem movimento, o controle de taxa do codificador aprende menos.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <format>
#include <limits>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

#include "granted_screen.hpp"
#include "md/core/quality.hpp"
#include "md/linux/video.hpp"

using namespace md;
using namespace md::test;

namespace {

constexpr Size kDisplay{1920, 1080};
constexpr std::size_t kPixels = std::size_t{1920} * 1080;
constexpr Micros kSharpBy{500'000}; // meta do PRD para refinar a imagem parada
constexpr Micros kSettled{1'600'000};
// A partir daqui a página não se distingue da original nem ampliada três vezes. O chiado em volta
// das letras só aparece perto de 30 dB.
constexpr double kSharp = 34.0;

// Diferença média entre a imagem e a página, em decibéis. Uma linha a cada três basta.
double likeness(std::span<const std::uint8_t> image, const std::vector<char>& page) {
    double sum = 0;
    std::size_t count = 0;
    const auto width = static_cast<std::size_t>(kDisplay.width);
    for (std::size_t row = 0; row < kPixels; row += width * 3) {
        for (std::size_t i = row; i < row + width; ++i, ++count) {
            const double difference = image[i] - static_cast<unsigned char>(page[i]);
            sum += difference * difference;
        }
    }
    return 10 * std::log10(255.0 * 255.0 / std::max(sum / static_cast<double>(count), 1e-3));
}

struct Shot {
    Micros at{0};
    std::array<double, 2> likeness{};
};
struct Encoded {
    Micros at{0};
    std::size_t bytes = 0;
};
// Uma página que passou a ocupar a tela, por rolagem ou por troca.
struct Turn {
    unsigned page = 0;
    std::string how;
    Micros at{0};
};

std::vector<Turn> turnsSince(Micros began) {
    std::vector<Turn> turns;
    std::ifstream log(kWindowLog);
    for (std::string line; std::getline(log, line);) {
        unsigned page = 0;
        std::array<char, 16> how{};
        long long at = 0;
        if (std::sscanf(line.c_str(), "pagina %u %15s %lld", &page, how.data(), &at) == 3 &&
            Micros{at} > began) {
            turns.push_back({page, how.data(), Micros{at}});
        }
    }
    return turns;
}

double toMs(Micros time) {
    return static_cast<double>(time.count()) / 1000.0;
}

} // namespace

int main(int argc, char** argv) {
    const std::uint32_t bitrate = argc > 1
                                      ? 1'000'000U * static_cast<std::uint32_t>(std::atoi(argv[1]))
                                      : referenceBitrate(kDisplay, 60, RouteKind::Lan);
    const bool slides = argc > 2 && std::string_view(argv[2]) == "slides";
    GrantedScreen screen(false);
    if (!check(screen.grant.has_value(), "saída virtual concedida")) return 1;
    const auto codec = findEncoder();
    const auto decoder = findDecoder();
    if (!check(codec && decoder, "codecs de H.264 disponíveis")) return 1;

    std::mutex mutex;
    std::array<std::vector<char>, 2> pages;
    std::vector<Shot> shots;
    std::vector<Encoded> encoded;
    int decodedFrames = 0;
    const auto decoded = CameraDecoder::start(
        *decoder, kDisplay,
        [&](std::span<const std::uint8_t> image) {
            const Micros now = SteadyClock::instance().now();
            const std::lock_guard lock(mutex);
            ++decodedFrames;
            if (pages[0].empty()) return;
            shots.push_back({now, {likeness(image, pages[0]), likeness(image, pages[1])}});
        },
        [] {});
    const auto encoder = ScreenEncoder::start(
        screen.source, *codec, {kDisplay, kDisplay, 60, bitrate},
        {.frame =
             [&](Bytes&& data, Micros, bool) {
                 decoded->push(data);
                 const std::lock_guard lock(mutex);
                 encoded.push_back({SteadyClock::instance().now(), data.size()});
             },
         .congested = [] { return false; },
         .failed = [] { std::puts("pipeline falhou"); }});
    check(eventually(
              [&] {
                  const std::lock_guard lock(mutex);
                  return decodedFrames > 0;
              },
              6'000),
          "a tela virtual aparece");
    std::printf("        codificador: %s, %.0f Mb/s\n", codec->label.c_str(), bitrate / 1e6);

    const std::string window =
        std::format("touch_window texto {} > {} 2>&1 &", slides ? "slides" : "", kWindowLog);
    if (std::system(window.c_str()) != 0) return 1;
    const auto fills = [] {
        const WindowReport report = windowReport();
        return report.home == "segunda" && report.size == kDisplay;
    };
    if (!check(eventually(fills, 8'000), "o texto ocupa a tela virtual")) return 1;
    {
        std::array<std::vector<char>, 2> drawn{readFile("/tmp/pagina-0.y"),
                                               readFile("/tmp/pagina-1.y")};
        if (!check(drawn[0].size() == kPixels && drawn[1].size() == kPixels, "páginas gravadas"))
            return 1;
        const std::lock_guard lock(mutex);
        pages = std::move(drawn);
    }
    const Micros began = SteadyClock::instance().now();
    std::this_thread::sleep_for(Millis{20'000});

    const std::vector<Turn> turns = turnsSince(began);
    const std::lock_guard lock(mutex);
    double worst = std::numeric_limits<double>::infinity();
    double resting = 0; // quadros por segundo com a página já parada
    for (std::size_t i = 0; i + 1 < turns.size(); ++i) {
        const Turn& turn = turns[i];
        // A nitidez em vigor em um instante é a da última imagem que chegou até ele.
        const auto sharpness = [&](Micros after) {
            double value = 0;
            for (const Shot& shot : shots) {
                if (shot.at > turn.at && shot.at <= turn.at + after) {
                    value = shot.likeness[turn.page];
                }
            }
            return value;
        };
        const auto first = std::ranges::find_if(shots, [&](const Shot& shot) {
            return shot.at > turn.at && shot.likeness[turn.page] > shot.likeness[turn.page ^ 1U];
        });
        if (first == shots.end()) continue;
        std::size_t largest = 0;
        for (const Encoded& frame : encoded) {
            if (frame.at > turn.at && frame.at <= turn.at + kSettled) {
                largest = std::max(largest, frame.bytes);
            }
        }
        const auto idle = std::ranges::count_if(encoded, [&](const Encoded& frame) {
            return frame.at > turn.at + Millis{1'100} && frame.at <= turn.at + Millis{1'600};
        });
        resting = std::max(resting, static_cast<double>(idle) * 2);
        std::printf("        página %u, %-7s: chega em %3.0f ms com %.1f dB; %.1f dB em 250 ms, "
                    "%.1f em 500 e %.1f parada; maior quadro %zu KB\n",
                    turn.page, turn.how.c_str(), toMs(first->at - turn.at),
                    first->likeness[turn.page], sharpness(Micros{250'000}), sharpness(kSharpBy),
                    sharpness(kSettled), largest / 1024);
        worst = std::min(worst, sharpness(kSharpBy));
    }
    check(turns.size() >= 6, "as páginas se alternam");
    check(worst >= kSharp,
          std::format("letras miúdas nítidas em até 500 ms (pior caso {:.1f} dB)", worst));
    check(
        resting <= 20,
        std::format("com a página parada, o fluxo descansa ({:.0f} quadros por segundo)", resting));
    return failures == 0 ? 0 : 1;
}
