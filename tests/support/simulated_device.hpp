// Aparelho simulado com mídia de verdade: decodifica a tela que recebe, toca, fala e filma.
#pragma once

#include <array>
#include <atomic>
#include <cmath>
#include <deque>
#include <memory>
#include <mutex>
#include <numbers>
#include <span>
#include <string>
#include <thread>
#include <vector>

#include "fake_device.hpp"
#include "simulated_media.hpp"

namespace md::test {

// Frequência aproximada pela contagem de passagens por zero, sem o silêncio das pontas. Só conta
// quem chega ao outro lado com amplitude de som: em uma falha, o chiado do codec cruza o zero sem
// parar.
inline double frequencyOf(std::span<const float> samples) {
    constexpr float kAudible = 0.05F;
    std::size_t first = 0;
    std::size_t last = samples.size();
    while (first < last && std::abs(samples[first]) < kAudible) ++first;
    while (last > first && std::abs(samples[last - 1]) < kAudible) --last;
    if (last - first < 4'800) return 0.0;
    int crossings = 0;
    bool positive = samples[first] > 0;
    for (const float sample : samples.subspan(first, last - first)) {
        if (std::abs(sample) < kAudible || (sample > 0) == positive) continue;
        positive = !positive;
        ++crossings;
    }
    return crossings / 2.0 / (static_cast<double>(last - first) / 48'000.0);
}

class SimulatedDevice final : public DevicePlatform, public Observed {
  public:
    static constexpr Size kPanel{1920, 1200};
    static constexpr Size kCheck{160, 100}; // imagem reduzida, suficiente para conferir cores

    // `voice` é a frequência do tom que faz o papel da voz de quem está no aparelho.
    explicit SimulatedDevice(const VideoCodec& decoder, Size panel = kPanel, double voice = 700)
        : codec_(decoder), numberRow_(numberRowOf(panel)), voice_(voice) {
        engine_ = std::make_unique<DeviceEngine>(
            DeviceEngine::Config{identity_, "Tablet de ensaio", "[]",
                                 [](const std::string&) { return true; }},
            *this);
        msg::DeviceCapabilities capabilities;
        capabilities.panel = panel;
        capabilities.densityDpi = 200;
        capabilities.decoder = {{4096, 2176}, 60, true};
        capabilities.encoder = {{1920, 1080}, 30, true};
        capabilities.frontCamera = true;
        capabilities.microphone = true;
        engine_->setCapabilities(capabilities);
        engine_->setView(panel);
        media_ = std::thread([this] { run(); });
    }
    ~SimulatedDevice() override {
        stopping_ = true;
        media_.join();
        {
            // As imagens que ainda estão nele chegam ao motor.
            const std::lock_guard lock(decoderMutex_);
            decoder_.reset();
        }
        engine_.reset();
    }

    [[nodiscard]] DeviceEngine& engine() { return *engine_; }
    [[nodiscard]] const Fingerprint& id() const { return identity_.fingerprint(); }
    [[nodiscard]] FeatureState state(Feature f) const { return snapshot.features[index(f)].state; }

    // Componentes YUV de um ponto da imagem recebida, em coordenadas de kCheck.
    [[nodiscard]] std::array<int, 3> colorAt(int x, int y) {
        const std::lock_guard lock(pictureMutex_);
        const auto w = static_cast<std::size_t>(kCheck.width);
        const auto h = static_cast<std::size_t>(kCheck.height);
        if (picture_.size() < w * h * 3 / 2) return {0, 0, 0};
        const auto column = static_cast<std::size_t>(x);
        const auto row = static_cast<std::size_t>(y);
        const std::size_t chroma = row / 2 * (w / 2) + column / 2;
        return {picture_[row * w + column], picture_[w * h + chroma],
                picture_[w * h * 5 / 4 + chroma]};
    }
    // Vermelho, verde e azul nos lugares em que a janela de ensaio os pinta. Em pé, a imagem
    // reduzida fica no meio, com margens dos lados.
    [[nodiscard]] bool seesTestWindow(Size panel = kPanel) {
        const int width = std::min(kCheck.width, kCheck.height * panel.width / panel.height);
        const int left = (kCheck.width - width) / 2;
        const auto red = colorAt(left + width / 4, 25);
        const auto green = colorAt(left + width * 3 / 4, 25);
        const auto blue = colorAt(left + width / 4, 75);
        return red[2] > 180 && red[1] < 128 && green[1] < 100 && green[2] < 100 && blue[1] > 180;
    }
    // Cada número de quadro diferente que a janela em movimento mostrou: quando apareceu aqui e
    // quando o PC o capturou.
    struct Sighting {
        unsigned code = 0;
        Micros at{0};
        Micros captured{0};
    };
    [[nodiscard]] std::vector<Sighting> takeSightings() {
        const std::lock_guard lock(pictureMutex_);
        return std::exchange(sightings_, {});
    }
    // Som recebido do PC desde a última chamada, só o canal esquerdo.
    [[nodiscard]] std::vector<float> takeHeard() {
        const std::lock_guard lock(pictureMutex_);
        return std::exchange(heard_, {});
    }

    std::atomic<int> screenFrames{0};
    std::atomic<int> decodedFrames{0};
    std::atomic<int> windowFrames{0}; // imagens em que a janela de ensaio apareceu
    DeviceSnapshot snapshot;
    msg::ScreenConfig screen;
    std::optional<CameraPlan> plan;
    int configured = 0;
    int stopped = 0;
    bool playing = false;
    bool recording = false;

  private:
    void snapshotChanged(const DeviceSnapshot& s) override {
        change([&] { snapshot = s; });
    }
    void screenConfigured(const msg::ScreenConfig& config) override {
        {
            const std::lock_guard lock(decoderMutex_);
            // Antes de tudo: uma imagem antiga não pode levar o instante de uma nova.
            decoder_.reset();
            {
                const std::lock_guard picture(pictureMutex_);
                captured_.clear();
            }
            decoder_ = PictureDecoder::start(
                codec_, kCheck,
                [this](std::span<const std::uint8_t> frame) { pictureReady(frame); }, [] {});
        }
        change([&] {
            ++configured;
            screen = config;
        });
    }
    void screenFrame(Message&& frame) override {
        ++screenFrames;
        const std::lock_guard lock(decoderMutex_);
        if (!decoder_ || !decoder_->push(frame.payload)) return;
        const std::lock_guard picture(pictureMutex_);
        captured_.push_back(frame.captureUs);
    }
    // Só conta como exibido o que saiu do decodificador, uma imagem para cada quadro que entrou.
    void pictureReady(std::span<const std::uint8_t> frame) {
        const Micros now = SteadyClock::instance().now();
        std::uint64_t captured = 0;
        {
            const std::lock_guard lock(pictureMutex_);
            picture_.assign(frame.begin(), frame.end());
            ++decodedFrames;
            if (!captured_.empty()) captured = captured_.front(), captured_.pop_front();
            unsigned code = 0;
            for (unsigned bit = 0; bit < 8; ++bit) {
                code |= (picture_[numberRow_ * 160 + 10 + bit * 20] > 128 ? 1U : 0U) << bit;
            }
            if (sightings_.empty() || sightings_.back().code != code) {
                sightings_.push_back({code, now, Micros(static_cast<std::int64_t>(captured))});
            }
        }
        if (seesTestWindow()) ++windowFrames;
        if (captured != 0) engine_->framePresented(captured, now);
    }
    void screenStopped() override {
        change([&] { ++stopped; });
    }
    void cameraPlanned(const std::optional<CameraPlan>& p) override {
        change([&] { plan = p; });
    }
    void cameraKeyframeNeeded() override {}
    void audioPlanned(bool playback, bool microphone) override {
        if (!playback) {
            const std::lock_guard lock(pictureMutex_);
            hearing_ = false;
        }
        change([&] {
            playing = playback;
            recording = microphone;
        });
    }

    // Linha da imagem reduzida em que a janela em movimento escreve o número do quadro. Uma tela
    // mais larga que a conferência chega com margens em cima e embaixo.
    static std::size_t numberRowOf(Size panel) {
        const RectF area = Viewport(panel, kCheck).contentRect();
        return static_cast<std::size_t>(area.y + area.height * 0.95);
    }

    // Toca o que chega, fala e filma, tudo no ritmo de 10 ms.
    void run() {
        // Um quadro só, repetido, faz o papel da câmera de todos os aparelhos do ensaio.
        static const Bytes red = redFrame();
        std::vector<float> out(960);
        std::vector<float> in(480);
        double phase = 0.0;
        auto next = std::chrono::steady_clock::now();
        for (int tick = 0; !stopping_; ++tick) {
            next += std::chrono::milliseconds{10};
            std::this_thread::sleep_until(next);
            const Micros now = SteadyClock::instance().now();
            const bool audible = engine_->playback().pull(out, now);
            {
                const std::lock_guard lock(pictureMutex_);
                // Depois do primeiro som, o silêncio de quando não há o que tocar também é ouvido.
                hearing_ = hearing_ || audible;
                for (std::size_t i = 0; hearing_ && i < out.size(); i += 2)
                    heard_.push_back(out[i]);
            }
            for (float& sample : in) {
                sample = 0.5F * static_cast<float>(std::sin(phase));
                phase =
                    std::fmod(phase + 2 * std::numbers::pi * voice_ / 48'000, 2 * std::numbers::pi);
            }
            engine_->microphone().push(in);
            // Três quadros a cada dez passos dão os 30 por segundo da câmera.
            if (tick * 3 / 10 == (tick + 1) * 3 / 10 || red.empty()) continue;
            std::optional<CameraPlan> current;
            change([&] { current = plan; });
            if (current) (void)engine_->sendCameraFrame(current->epoch, Bytes(red), now, true);
        }
    }

    const Identity identity_ = *Identity::create();
    const VideoCodec codec_;
    const std::size_t numberRow_;
    const double voice_;
    std::mutex decoderMutex_;
    std::unique_ptr<PictureDecoder> decoder_;
    std::mutex pictureMutex_;
    std::vector<std::uint8_t> picture_;
    std::vector<float> heard_;
    bool hearing_ = false;
    std::deque<std::uint64_t> captured_;
    std::vector<Sighting> sightings_;
    std::atomic<bool> stopping_{false};
    std::unique_ptr<DeviceEngine> engine_;
    std::thread media_;
};

} // namespace md::test
