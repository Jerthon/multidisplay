// Sessão completa de ensaio: o computador de verdade, um aparelho simulado, a rede simulada entre
// os dois e um programa comum usando cada dispositivo virtual.
#pragma once

#include <algorithm>
#include <array>
#include <format>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "md/host/engine.hpp"
#include "md/system/computer.hpp"
#include "measures.hpp"
#include "programs.hpp"
#include "simulated_network.hpp"

namespace md::test {

// O computador de verdade, com um medidor onde o som dos programas chega. Separa uma falha do
// MultiDisplay de uma falha do programa que toca.
class MeasuredPlatform final : public HostPlatform {
  public:
    MeasuredPlatform() {
        computer_.setRememberScreen(true); // a primeira autorização vale para todas as conexões
    }

    [[nodiscard]] HostAbilities abilities() override { return real_->abilities(); }
    [[nodiscard]] bool intact() override { return real_->intact(); }
    [[nodiscard]] std::unique_ptr<VirtualScreen> openScreen(bool withTouch,
                                                            VirtualScreen::Events events) override {
        return real_->openScreen(withTouch, std::move(events));
    }
    [[nodiscard]] std::unique_ptr<AudioDevice>
    openSpeakers(std::function<void(std::span<const float>)> sink) override {
        return real_->openSpeakers([this, sink = std::move(sink)](std::span<const float> samples) {
            {
                const std::lock_guard lock(mutex_);
                const Micros now = SteadyClock::instance().now();
                if (source_.heard()) {
                    longestPause_ = std::max(longestPause_, now - delivered_);
                    frames_ += samples.size() / 2;
                } else {
                    began_ = now;
                }
                delivered_ = now;
                source_.add(samples, 2);
            }
            sink(samples);
        });
    }
    [[nodiscard]] std::unique_ptr<AudioDevice>
    openMicrophone(std::function<void(std::span<float>)> source) override {
        return real_->openMicrophone(std::move(source));
    }
    [[nodiscard]] std::unique_ptr<CameraOutput> openCamera(CameraOutput::Events events) override {
        return real_->openCamera(std::move(events));
    }

    // Quanto áudio o sistema de som entregou para o tempo que passou, e as falhas dele.
    [[nodiscard]] std::string soundAtSource() {
        const std::lock_guard lock(mutex_);
        const double due = static_cast<double>((delivered_ - began_).count()) * 0.048;
        return std::format("{:.2f}% do áudio, maior silêncio {:.0f} ms, maior espera {:.0f} ms;{}",
                           static_cast<double>(frames_) / due * 100.0, source_.longestMs(),
                           static_cast<double>(longestPause_.count()) / 1000.0, source_.gaps());
    }
    [[nodiscard]] double silenceAtSourceMs() {
        const std::lock_guard lock(mutex_);
        return source_.longestMs();
    }

  private:
    Computer computer_;
    const std::shared_ptr<HostPlatform> real_ = computer_.platform(1);
    std::mutex mutex_;
    GapMeter source_;
    std::size_t frames_ = 0;
    Micros began_{0};
    Micros delivered_{0};
    Micros longestPause_{0};
};

// O que o aparelho viu e sentiu em um trecho da sessão.
struct Observation {
    Sightings sightings;
    std::vector<double> reactions; // do toque à reação visível, em milissegundos
    std::vector<double> cameraFps; // uma por segundo
    std::vector<Stall> stalls;     // uma por segundo
};

class FullSession {
  public:
    explicit FullSession(Size size)
        : panel(size),
          host({*Identity::create(), "[]", [](const std::string&) { return true; },
                named("PC de ensaio"),
                // Vive tanto quanto o ensaio, e não quanto a sessão.
                [this](std::int32_t) {
                    return std::shared_ptr<HostPlatform>(std::shared_ptr<void>(), &platform);
                },
                [](const HostSettings&) {}, [this](const HostSnapshot& s) { changed(s); },
                [](std::int32_t) {}}),
          listener(TcpListener::open({kHostAddress, 0}, {},
                                     [this](auto channel, const auto& peer) {
                                         host.accept({std::move(channel), RouteKind::Lan,
                                                      kHostAddress, peer});
                                     })),
          phone(*findDecoder(), size) {
        std::printf("        codificador: %s, tela de %dx%d\n", findEncoder()->label.c_str(),
                    panel.width, panel.height);
    }

    // Primeira conexão, com a resposta da pessoa no computador.
    bool pair() {
        host.openPairing(listener->endpoint());
        seen.wait([&] { return !pairing.uri.empty(); });
        phone.engine().connect(*Invite::parse(pairing.uri));
        seen.wait([&] { return pairing.asking; });
        host.answerPairing(true);
        return eventually([&] { return phone.decodedFrames > 0; }, 10'000);
    }
    // As seguintes não perguntam nada. Verdadeiro quando a imagem chega no prazo do PRD.
    bool connect() {
        const int before = phone.decodedFrames;
        phone.engine().connect(listener->endpoint(), false);
        return eventually([&] { return phone.decodedFrames > before; }, 8'000);
    }
    // Encerra pelo aparelho. Verdadeiro quando nenhuma tela sobra.
    bool leave() {
        phone.engine().disconnect();
        seen.wait([&] { return snapshot.phase == HostPhase::Idle; });
        return eventually([] { return !secondScreenExists(); }, 4'000);
    }

    // Abre na segunda tela a janela em movimento. Só depois da primeira imagem: antes dela o GNOME
    // ainda não criou a tela, e a janela iria para a outra.
    bool openWindow(const char* mode) {
        const auto command = std::format("touch_window {} > {} 2>&1 &", mode, kWindowLog);
        return std::system(command.c_str()) == 0 &&
               eventually([&] { return phone.seesTestWindow(); }, 8'000);
    }
    bool turnEverythingOn() {
        setFeature(Feature::Playback, true);
        setFeature(Feature::Touch, true);
        for (const Feature f : {Feature::Microphone, Feature::Camera}) {
            setFeature(f, true);
            phone.wait([&] {
                return std::ranges::find(phone.snapshot.approvals, f) !=
                       phone.snapshot.approvals.end();
            });
            phone.engine().answerApproval(f, true);
        }
        return seen.wait([&] { return allOn(); });
    }
    void setFeature(Feature feature, bool on) { host.session(phone.id())->setFeature(feature, on); }
    // Só sob a trava de `seen`.
    [[nodiscard]] bool allOn() const {
        return std::ranges::all_of(
            snapshot.features, [](const FeatureStatus& f) { return f.state == FeatureState::On; });
    }

    void startPrograms(int seconds) {
        programs_.emplace("", seconds, voice);
        std::this_thread::sleep_for(Millis{2'000});
        (void)phone.takeSightings();
        (void)phone.takeHeard();
    }
    void waitPrograms() { programs_.reset(); }

    // Usa a sessão até `until`: toca a janela e espera a reação aparecer no aparelho antes de tocar
    // de novo, até completar `touches` amostras. O fim é um horário, e não uma duração, para que um
    // ensaio longo não termine depois dos programas que ele mede.
    void observe(Observation& into, std::size_t touches, Micros until) {
        StallMeter stalls;
        const auto left = [&] { return until - SteadyClock::instance().now(); };
        const auto cornerLit = [&] { return phone.colorAt(10, 10)[0] > 128; };
        const PointF at{panel.width / 2.0, panel.height / 4.0};
        while (left() > Micros{0}) {
            if (into.reactions.size() >= touches) {
                std::this_thread::sleep_for(left());
                continue;
            }
            const bool lit = cornerLit();
            const Micros start = SteadyClock::instance().now();
            phone.engine().touch({{1, TouchPhase::Down, at}});
            while (cornerLit() == lit && elapsedMs(start) < 1'000)
                std::this_thread::sleep_for(Millis{1});
            into.reactions.push_back(elapsedMs(start));
            phone.engine().touch({{1, TouchPhase::Up, at}});
            std::this_thread::sleep_for(Millis{20});
        }
        const auto fresh = phone.takeSightings();
        into.sightings.insert(into.sightings.end(), fresh.begin(), fresh.end());
        speaker.add(phone.takeHeard());
        seen.change([&] { into.cameraFps.push_back(snapshot.metrics.cameraFps); });
        into.stalls.push_back(stalls.take());
    }

    // Cada mudança de qualidade que o computador anunciou, com o instante.
    struct QualityStep {
        Micros at{0};
        msg::QualityNotice notice;
    };
    void printQuality(Micros origin) {
        seen.change([&] {
            for (const auto& [at, notice] : qualitySteps) {
                std::printf("        %+7.1f s: degrau %d, %dx%d a %d, %.1f Mb/s, %s\n",
                            static_cast<double>((at - origin).count()) / 1e6, notice.level,
                            notice.video.width, notice.video.height, notice.fps,
                            notice.bitrate / 1e6, std::string(toString(notice.cause)).c_str());
            }
        });
    }

    // Parte do período, de 0 a 1, em que a imagem esteve no degrau de referência.
    double referenceShare(Micros from, Micros to) {
        Micros reduced{0};
        seen.change([&] {
            Micros since = from;
            bool low = false;
            for (const QualityStep& step : qualitySteps) {
                const Micros at = std::clamp(step.at, from, to);
                if (low) reduced += at - since;
                since = at;
                low = step.notice.level > 0;
            }
            if (low) reduced += to - since;
        });
        return 1.0 -
               static_cast<double>(reduced.count()) / static_cast<double>((to - from).count());
    }

    const Size panel;
    MeasuredPlatform platform;
    Observed seen;
    // Sob a trava de `seen`.
    SessionSnapshot snapshot;
    PairingView pairing;
    std::vector<QualityStep> qualitySteps;
    HostEngine host;
    std::unique_ptr<TcpListener> listener;
    SimulatedDevice phone;
    GapMeter speaker; // som do computador ouvido no aparelho
    GapMeter voice;   // voz do aparelho gravada no computador

  private:
    static HostSettings named(const char* name) {
        HostSettings settings;
        settings.displayName = name;
        return settings;
    }
    void changed(const HostSnapshot& s) {
        seen.change([&] {
            pairing = s.pairing;
            if (s.sessions.empty()) return;
            snapshot = s.sessions.front();
            const msg::QualityNotice& quality = snapshot.quality;
            if (qualitySteps.empty() || qualitySteps.back().notice.level != quality.level ||
                qualitySteps.back().notice.cause != quality.cause) {
                qualitySteps.push_back({SteadyClock::instance().now(), quality});
            }
        });
    }

    std::optional<Programs> programs_;
};

} // namespace md::test
