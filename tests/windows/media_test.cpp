// Codecs e som, com as peças do próprio computador. Onde uma falta, o teste dela é pulado.
#include <array>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <mutex>
#include <numbers>
#include <numeric>
#include <span>
#include <thread>
#include <vector>

#include <gtest/gtest.h>

#include "h264_decoder.hpp"
#include "h264_encoder.hpp"
#include "md/media/h264.hpp"
#include "programs.hpp"
#include "wine.hpp"

namespace md::win {
namespace {

using namespace std::chrono_literals;
using test::note;
using test::Recorder;

// ---- Vídeo ----

constexpr Size kVideo{1280, 720};
constexpr std::size_t kFrames = 30;
constexpr std::size_t kAskedKeyframe = 20;

constexpr Micros instantOf(std::size_t frame) {
    return Micros{static_cast<std::int64_t>(frame) * 33'333};
}

// Metade escura, metade clara, e uma faixa que anda para haver o que codificar.
void paint(const pixels::Nv12& image, std::size_t frame) {
    for (std::int32_t y = 0; y < image.size.height; ++y) {
        std::uint8_t* const line = image.luma + static_cast<std::size_t>(y) * image.stride;
        std::fill_n(line, image.size.width / 2, std::uint8_t{60});
        std::fill_n(line + image.size.width / 2, image.size.width / 2, std::uint8_t{190});
        if (static_cast<std::size_t>(y / 16) == frame)
            std::fill_n(line, image.size.width, std::uint8_t{120});
    }
    for (std::int32_t y = 0; y < image.size.height / 2; ++y) {
        std::uint8_t* const line = image.chroma + static_cast<std::size_t>(y) * image.stride;
        for (std::int32_t x = 0; x < image.size.width; x += 2) {
            line[x] = 90;
            line[x + 1] = 160;
        }
    }
}

double average(const std::uint8_t* plane, std::size_t stride, std::int32_t left, std::int32_t width,
               std::int32_t top, std::int32_t height, std::int32_t step = 1) {
    double sum = 0;
    int count = 0;
    for (std::int32_t y = top; y < top + height; ++y) {
        for (std::int32_t x = left; x < left + width; x += step, ++count) {
            sum += plane[static_cast<std::size_t>(y) * stride + static_cast<std::size_t>(x)];
        }
    }
    return sum / count;
}

struct Seen {
    double dark = 0;
    double light = 0;
    double blue = 0;
    double red = 0;
    Size size;
};

TEST(WindowsVideo, OQueSeCodificaVoltaIgual) {
    const std::vector<VideoCodec> writers = encoders();
    // O do Wine ignora o pedido de um quadro de referência, e por isso não passa na escolha.
    const std::optional<VideoCodec> writer = !runningOnWine()  ? findEncoder()
                                             : writers.empty() ? std::nullopt
                                                               : std::optional(writers.front());
    const std::optional<VideoCodec> reader = decoder();
    if (writers.empty() || !reader) GTEST_SKIP() << "este computador não tem os codecs";
    ASSERT_TRUE(writer) << "nenhum codificador deste computador passou no ensaio";
    std::mutex mutex;
    std::condition_variable changed;
    std::vector<Seen> seen;
    bool failed = false;
    const auto decoder = H264Decoder::open(
        *reader,
        [&](const pixels::Nv12& image) {
            const std::int32_t half = image.size.width / 2;
            // Longe da divisa e da faixa, que a compressão espalha um pouco.
            const std::int32_t top = image.size.height - 100;
            const Seen each{
                average(image.luma, image.stride, 0, half - 32, top, 64),
                average(image.luma, image.stride, half + 32, half - 32, top, 64),
                average(image.chroma, image.stride, 0, image.size.width, top / 2, 32, 2),
                average(image.chroma + 1, image.stride, 0, image.size.width, top / 2, 32, 2),
                image.size};
            const std::lock_guard lock(mutex);
            seen.push_back(each);
            changed.notify_all();
        },
        [&] {
            const std::lock_guard lock(mutex);
            failed = true;
            changed.notify_all();
        });
    ASSERT_TRUE(decoder);

    std::vector<Micros> instants;
    std::vector<std::size_t> keyframes;
    const auto encoder = H264Encoder::open(
        *writer, {kVideo, 30, 4'000'000}, [&](Bytes&& data, Micros captured, bool keyframe) {
            const std::lock_guard lock(mutex);
            if (keyframe) {
                EXPECT_TRUE(h264::startsSequence(data)) << "o aparelho não conseguiria começar";
                keyframes.push_back(instants.size());
            }
            instants.push_back(captured);
            EXPECT_TRUE(decoder->push(data));
        });
    ASSERT_TRUE(encoder);
    // O decodificador do Wine só percebe o fim de um quadro quando chegam os dois seguintes.
    const std::size_t held = runningOnWine() ? 2 : 0;
    for (std::size_t frame = 0; frame < kFrames; ++frame) {
        ASSERT_EQ(encoder->encode([&](const pixels::Nv12& image) { paint(image, frame); },
                                  instantOf(frame), frame == 0 || frame == kAskedKeyframe),
                  H264Encoder::Result::Accepted);
        // Um quadro por vez, como na captura: nenhum pode depender do seguinte para sair.
        std::unique_lock lock(mutex);
        ASSERT_TRUE(changed.wait_for(
            lock, 5s,
            [&] { return failed || (instants.size() > frame && seen.size() + held > frame); }))
            << "quadro " << frame << ": " << writer->label << " entregou " << instants.size()
            << " e " << reader->label << ", " << seen.size();
        ASSERT_FALSE(failed);
    }
    const std::lock_guard lock(mutex);
    ASSERT_EQ(instants.size(), kFrames);
    for (std::size_t frame = 0; frame < kFrames; ++frame)
        EXPECT_EQ(instants[frame], instantOf(frame));
    if (!runningOnWine()) {
        EXPECT_EQ(keyframes, (std::vector{std::size_t{0}, kAskedKeyframe}));
    }
    for (const Seen& each : seen) {
        EXPECT_EQ(each.size, kVideo);
        EXPECT_NEAR(each.dark, 60, 4);
        EXPECT_NEAR(each.light, 190, 4);
        EXPECT_NEAR(each.blue, 90, 4);
        EXPECT_NEAR(each.red, 160, 4);
    }
}

// ---- Som ----

constexpr double kNote = 440;

// Quanto de uma nota há em um canal, de 0 a 1 (Goertzel).
double amount(std::span<const float> samples, std::size_t channels, double frequency) {
    double real = 0;
    double imaginary = 0;
    const std::size_t count = samples.size() / channels;
    for (std::size_t i = 0; i < count; ++i) {
        const double angle =
            2 * std::numbers::pi * frequency * static_cast<double>(i) / kSampleRate;
        real += samples[i * channels] * std::cos(angle);
        imaginary += samples[i * channels] * std::sin(angle);
    }
    return 2 * std::hypot(real, imaginary) / static_cast<double>(count);
}

TEST(WindowsSound, OAparelhoOuveOQueTocaNesteComputador) {
    if (!endpoint({})) GTEST_SKIP() << "este computador não tem saída de som";
    std::mutex mutex;
    std::vector<float> heard;
    DesktopSound sound([&](std::span<const float> samples) {
        const std::lock_guard lock(mutex);
        heard.insert(heard.end(), samples.begin(), samples.end());
    });
    const Playback playing({}, 2, note(kNote, 2), nullptr);
    std::this_thread::sleep_for(300ms);
    {
        const std::lock_guard lock(mutex);
        EXPECT_TRUE(heard.empty()) << "desligado, ele não pode ouvir nada";
    }
    sound.setActive(true);
    for (int i = 0; i < 500; ++i) {
        std::this_thread::sleep_for(20ms);
        const std::lock_guard lock(mutex);
        if (heard.size() > std::size_t{2 * kSampleRate}) break;
    }
    sound.setActive(false);
    std::this_thread::sleep_for(200ms);
    std::size_t before = 0;
    {
        const std::lock_guard lock(mutex);
        before = heard.size();
        ASSERT_GT(before, std::size_t{2 * kSampleRate}); // um segundo em dois canais
        const std::span<const float> last = std::span(heard).last(kSampleRate / 2);
        EXPECT_GT(amount(last, 2, kNote), 0.3);
        EXPECT_LT(amount(last, 2, kNote * 3), 0.05);
    }
    std::this_thread::sleep_for(300ms);
    const std::lock_guard lock(mutex);
    EXPECT_EQ(heard.size(), before) << "desligado de novo, ele continuou ouvindo";
}

TEST(WindowsSound, AVozSaiPeloCaboVirtualSoEnquantoAlguemGrava) {
    const std::optional<VirtualCable> cable = virtualCable(1);
    if (!cable) GTEST_SKIP() << "este computador não tem um cabo de áudio virtual";
    std::atomic<int> asked{0};
    auto voice = note(kNote, 1);
    const Playback playing(
        cable->input, 1,
        [&](std::span<float> out) {
            ++asked;
            voice(out);
        },
        [&] { return busy(cable->output); });
    std::this_thread::sleep_for(700ms);
    EXPECT_EQ(asked, 0) << "sem ninguém gravando, o microfone do aparelho ficaria aberto à toa";
    {
        const Recorder recorder(cable->output);
        ASSERT_TRUE(recorder.ready());
        const std::vector<float> heard = recorder.listen(kSampleRate);
        ASSERT_GE(heard.size(), std::size_t{kSampleRate});
        const std::span<const float> last = std::span(heard).last(kSampleRate / 4);
        EXPECT_GT(amount(last, 1, kNote), 0.3);
        EXPECT_LT(amount(last, 1, kNote * 3), 0.05);
    }
    std::this_thread::sleep_for(1s);
    const int after = asked;
    std::this_thread::sleep_for(500ms);
    EXPECT_EQ(asked, after) << "a gravação acabou, e o microfone do aparelho continuou aberto";
}

} // namespace
} // namespace md::win
