// Ensaio dos dispositivos virtuais: programas comuns do sistema tocam, gravam e filmam por eles.
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <numbers>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include <dlfcn.h>

#include "md/core/clock.hpp"
#include "md/linux/pipewire_nodes.hpp"
#include "md/linux/portal.hpp"
#include "md/system/test_tone.hpp"
#include "probe.hpp"

using namespace md;
using namespace md::test;

// Fica no lugar da função do PipeWire neste programa. Fechar demora, como quando falta memória e o
// código dela precisa voltar do disco.
extern "C" void pw_stream_destroy(struct pw_stream* stream) {
    static const auto original =
        reinterpret_cast<void (*)(struct pw_stream*)>(::dlsym(RTLD_NEXT, "pw_stream_destroy"));
    std::this_thread::sleep_for(Millis{30});
    original(stream);
}

// Também no lugar da função do PipeWire: a câmera a chama a cada vez que combina o formato.
static std::atomic<int> agreements{0};
extern "C" int pw_stream_update_params(struct pw_stream* stream, const struct spa_pod** params,
                                       std::uint32_t count) {
    static const auto original =
        reinterpret_cast<int (*)(struct pw_stream*, const struct spa_pod**, std::uint32_t)>(
            ::dlsym(RTLD_NEXT, "pw_stream_update_params"));
    ++agreements;
    return original(stream, params, count);
}

namespace {

constexpr const char* kSpeakers = "multidisplay.speakers";

// Frequência aproximada pela contagem de passagens por zero, ignorando o silêncio das pontas.
double frequencyOf(const std::vector<float>& samples) {
    const auto loud = [](float v) { return std::abs(v) > 0.05F; };
    const auto first = std::ranges::find_if(samples, loud);
    const auto last = std::find_if(samples.rbegin(), samples.rend(), loud).base();
    if (last - first < 4'800) return 0.0;
    int crossings = 0;
    for (auto it = first + 1; it != last; ++it) crossings += (*(it - 1) < 0) != (*it < 0) ? 1 : 0;
    return crossings / 2.0 / (static_cast<double>(last - first) / 48'000.0);
}

// Média de cada componente do último quadro YUY2 gravado.
std::array<double, 3> lastFrameColor(const char* path) {
    const std::vector<char> data = readFile(path);
    constexpr std::size_t kFrame =
        static_cast<std::size_t>(VirtualCamera::kSize.width) * VirtualCamera::kSize.height * 2;
    if (data.size() < kFrame) return {0, 0, 0};
    std::array<double, 3> sum{};
    for (std::size_t i = data.size() - kFrame; i + 3 < data.size(); i += 4) {
        const auto at = [&](std::size_t n) {
            return static_cast<double>(static_cast<unsigned char>(data[i + n]));
        };
        sum[0] += (at(0) + at(2)) / 2;
        sum[1] += at(1);
        sum[2] += at(3);
    }
    for (double& value : sum) value /= static_cast<double>(kFrame) / 4;
    return sum;
}

bool near(double value, double expected, double margin) {
    return std::abs(value - expected) <= margin;
}

// Faz as vezes da placa de som do computador, com a prioridade que o sistema dá às verdadeiras.
bool addSoundCard(const std::string& name, const std::string& mediaClass, int priority) {
    return run("pw-cli create-node adapter '{ factory.name=support.null-audio-sink "
               "object.linger=true audio.position=[ FL FR ] node.name=" +
               name + " media.class=" + mediaClass +
               " priority.session=" + std::to_string(priority) + " }'");
}

bool isDefault(const std::string& kind, const std::string& name) {
    return run("pw-metadata 0 default.audio." + kind + " | grep -q '\"" + name + "\"'");
}

// Verdadeiro quando o RTKit simulado recebeu o pedido de uma thread deste processo. Os programas
// chamados pelo ensaio também pedem, mas pelo caminho deles.
bool askedRealtime() {
    std::ifstream log("/tmp/system.log");
    constexpr std::string_view kRequest = "tempo real ";
    for (std::string line; std::getline(log, line);) {
        if (line.starts_with(kRequest) &&
            std::filesystem::exists("/proc/self/task/" + line.substr(kRequest.size()))) {
            return true;
        }
    }
    return false;
}

} // namespace

int main() {
    // No uso real o portal já está no ar, e é a ele que o PipeWire pediria prioridade por padrão.
    check(queryPortal(Micros{10'000'000}).has_value(), "o portal do sistema está no ar");
    const auto host = PipeWireHost::connect();
    check(host != nullptr, "conexão com o PipeWire");
    if (!host) return 1;

    check(addSoundCard("placa-saida", "Audio/Sink", 1'000) &&
              addSoundCard("placa-entrada", "Audio/Source/Virtual", 2'000),
          "computador com placa de som");
    std::mutex mutex;
    std::vector<float> heard;
    auto speakers =
        VirtualSpeakers::create(host, {"MultiDisplay Speakers", kSpeakers}, [&](auto samples) {
            const std::lock_guard lock(mutex);
            for (std::size_t i = 0; i < samples.size(); i += 2) heard.push_back(samples[i]);
        });
    double phase = 0;
    auto microphone = VirtualMicrophone::create(
        host, {"MultiDisplay Microphone", "multidisplay.microphone"}, [&](auto samples) {
            for (float& sample : samples) {
                sample = 0.5F * static_cast<float>(std::sin(phase));
                phase += 2 * std::numbers::pi * 1'000 / 48'000;
            }
        });
    auto camera = VirtualCamera::create(host, {"MultiDisplay Camera", "multidisplay.camera"});
    check(speakers && microphone && camera, "três dispositivos criados");
    const auto listed = [] {
        return run("pw-cli ls Node | grep multidisplay.speakers") &&
               run("pw-cli ls Node | grep multidisplay.microphone") &&
               run("pw-cli ls Node | grep multidisplay.camera");
    };
    check(eventually(listed, 5'000), "os programas enxergam os três dispositivos");
    // O ícone de som do KDE esconde os que se declaram virtuais.
    check(run("pw-cli info multidisplay.speakers | grep 'node.virtual = \"false\"'") &&
              run("pw-cli info multidisplay.microphone | grep 'node.virtual = \"false\"'"),
          "o som do aparelho se apresenta como o de uma placa");
    // Pelo portal, o caminho padrão, um portal travado prenderia também o som.
    check(eventually(askedRealtime, 5'000), "a thread do som pede prioridade direto ao RTKit");

    check(run("gst-launch-1.0 -q audiotestsrc num-buffers=50 freq=440 volume=0.5 "
              "! audio/x-raw,rate=48000,channels=2 ! wavenc ! filesink location=/tmp/tone.wav") &&
              run("timeout 8 pw-play --target multidisplay.speakers /tmp/tone.wav"),
          "um programa toca som no alto-falante virtual");
    {
        const std::lock_guard lock(mutex);
        const double frequency = frequencyOf(heard);
        std::printf("        %zu amostras, %.1f Hz\n", heard.size(), frequency);
        check(near(frequency, 440, 5), "o som chega íntegro (440 Hz)");
    }

    run("timeout 2 pw-record --target multidisplay.microphone --rate 48000 --channels 1 "
        "--format f32 --raw /tmp/voice.raw");
    {
        const std::vector<char> raw = readFile("/tmp/voice.raw");
        std::vector<float> samples(raw.size() / sizeof(float));
        std::memcpy(samples.data(), raw.data(), samples.size() * sizeof(float));
        const double frequency = frequencyOf(samples);
        std::printf("        %zu amostras, %.1f Hz\n", samples.size(), frequency);
        check(near(frequency, 1'000, 10), "um programa grava o microfone virtual (1000 Hz)");
    }
    // A thread do som pode estar no meio de um bloco quando o dispositivo fecha.
    for (int round = 0; round < 3; ++round) {
        const auto tone = TestTone::play(kSpeakers);
        std::this_thread::sleep_for(Millis{200});
    }
    check(host->alive(), "fechar um dispositivo com som passando não derruba o programa");
    // Só depois de usados: antes disso o sistema poderia ainda não ter escolhido entre eles e a
    // placa.
    const auto kept = [] {
        return isDefault("sink", "placa-saida") && isDefault("source", "placa-entrada");
    };
    check(eventually(kept, 5'000), "o som dos outros programas continua na placa do computador");

    check(!camera->inUse(), "a câmera fica parada enquanto ninguém a usa");
    const auto film = [&](const char* path) {
        return run(std::string("timeout 8 gst-launch-1.0 -q pipewiresrc "
                               "target-object=multidisplay.camera num-buffers=20 "
                               "! video/x-raw,format=YUY2,width=1280,height=720 "
                               "! filesink location=") +
                   path);
    };
    check(film("/tmp/neutral.yuv"), "um programa abre a câmera virtual");
    const auto neutral = lastFrameColor("/tmp/neutral.yuv");
    std::printf("        neutro: %.0f %.0f %.0f\n", neutral[0], neutral[1], neutral[2]);
    check(near(neutral[0], 36, 1) && near(neutral[1], 144, 1) && near(neutral[2], 120, 1),
          "sem imagem do aparelho, aparece o quadro neutro");
    // Uma saída de vídeo descarta a imagem que chega fora da hora. Sem a hora, só 3 destas 60
    // apareciam, como uma foto. A folga é para um computador ocupado.
    const int before = agreements;
    check(run("test $(timeout 8 gst-launch-1.0 -v pipewiresrc target-object=multidisplay.camera "
              "num-buffers=60 ! video/x-raw ! fakesink silent=false sync=true "
              "max-lateness=20000000 | grep -c '= chain') -ge 30"),
          "a câmera não congela em um programa que mostra cada imagem na hora dela");
    // Refeita no meio da leitura, uma ligação em cada cem tirava do programa a memória que ele lia.
    check(agreements - before == 1, "a ligação com o programa é feita uma vez só");
    check(run("pw-cli enum-params multidisplay.camera EnumFormat > /tmp/offers "
              "&& grep -q VideoFormat:I420 /tmp/offers && ! grep -q Choice /tmp/offers"),
          "cada oferta tem um formato só, como os navegadores exigem");

    std::vector<std::uint8_t> frame(1280 * 720 * 3 / 2, 200);
    std::fill(frame.begin() + 1280 * 720, frame.begin() + 1280 * 720 * 5 / 4, std::uint8_t{90});
    std::fill(frame.begin() + 1280 * 720 * 5 / 4, frame.end(), std::uint8_t{170});
    camera->show(frame);
    std::atomic<bool> used{false};
    std::thread watcher([&] {
        for (int i = 0; i < 300 && !used; ++i) {
            used = camera->inUse();
            std::this_thread::sleep_for(Millis{10});
        }
    });
    const auto start = std::chrono::steady_clock::now();
    const bool filmed = film("/tmp/image.yuv");
    const double seconds =
        std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    watcher.join();
    const auto image = lastFrameColor("/tmp/image.yuv");
    std::printf("        imagem: %.0f %.0f %.0f em %.1f s\n", image[0], image[1], image[2],
                seconds);
    check(filmed && near(image[0], 200, 1) && near(image[1], 90, 1) && near(image[2], 170, 1),
          "a imagem do aparelho aparece com as cores certas");
    check(used, "o uso da câmera é percebido");
    check(eventually([&] { return !camera->inUse(); }), "e o fim do uso também");

    speakers.reset();
    microphone.reset();
    camera.reset();
    check(eventually([] { return !run("pw-cli ls Node | grep multidisplay"); }),
          "os dispositivos somem ao encerrar");
    return failures == 0 ? 0 : 1;
}
