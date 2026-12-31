#include <atomic>
#include <optional>
#include <utility>

#include "md/macos/audio.hpp"
#include "md/macos/virtual_display.hpp"
#include "md/system/computer.hpp"
#include "screen.hpp"

namespace md {
namespace {

// O que é de um aparelho só.
class MacPlatform final : public HostPlatform {
  public:
    MacPlatform(ScreenCommon& screens, std::int32_t number) : screens_(screens), number_(number) {}

    // Refeito a cada conexão: a pessoa pode ter instalado algo desde a última. As permissões não
    // entram aqui, porque o macOS só as pede quando a função é usada.
    [[nodiscard]] HostAbilities abilities() override {
        cable_ = findCable();
        HostAbilities result;
        const auto set = [&](Feature feature, bool value) {
            result.available[index(feature)] = value;
        };
        const std::optional<VideoCodec>& encoder = screens_.codec;
        const bool screen = encoder.has_value() && VirtualDisplay::supported();
        set(Feature::Screen, screen);
        set(Feature::Touch, screen);
        set(Feature::Playback, true);
        set(Feature::Microphone, cable_.has_value());
        // Sem nome: o aparelho repete o som deste computador, sem ser uma saída a mais.
        result.speakers.node = "default";
        if (cable_) result.microphone = {cable_->name, cable_->uid};
        result.screen = screenAlias(number_);
        result.encoder = encoder ? encoder->label : "";
        result.placement = Computer::canArrange();
        return result;
    }

    // Só o cabo de áudio vem e vai, quando a pessoa o instala ou remove. O resto se refaz sozinho.
    [[nodiscard]] bool intact() override { return findCable().has_value() == cable_.has_value(); }

    [[nodiscard]] std::unique_ptr<VirtualScreen> openScreen(bool withTouch,
                                                            VirtualScreen::Events events) override {
        if (!screens_.codec) return nullptr;
        return std::make_unique<MacScreen>(screens_, number_, withTouch, touchless_,
                                           std::move(events));
    }

    [[nodiscard]] std::unique_ptr<AudioDevice>
    openSpeakers(std::function<void(std::span<const float>)> sink) override {
        return std::make_unique<DesktopSound>(std::move(sink));
    }

    [[nodiscard]] std::unique_ptr<AudioDevice>
    openMicrophone(std::function<void(std::span<float>)> source) override {
        if (!cable_) return nullptr;
        return std::make_unique<CableMicrophone>(cable_->uid, std::move(source));
    }

    // Uma câmera virtual exige uma extensão que a Apple só aceita de quem tem conta de desenvolvedor.
    [[nodiscard]] std::unique_ptr<CameraOutput>
    openCamera(CameraOutput::Events /*events*/) override {
        return nullptr;
    }

  private:
    ScreenCommon& screens_;
    const std::int32_t number_;
    const MacScreen::Touchless touchless_ = std::make_shared<std::atomic<Micros::rep>>(0);
    std::optional<AudioCable> cable_;
};

} // namespace

struct Computer::Impl {
    // Procurar o codificador abre a placa de vídeo; basta uma vez por execução.
    ScreenCommon screens{findEncoder()};
};

Computer::Computer() : impl_(std::make_unique<Impl>()) {}
Computer::~Computer() = default;

std::string_view Computer::system() {
    return "macos";
}

bool Computer::canArrange() {
    return true;
}

bool Computer::cameraReachesAll(std::int32_t /*number*/) {
    return true;
}

std::shared_ptr<HostPlatform> Computer::platform(std::int32_t number) {
    return std::make_shared<MacPlatform>(impl_->screens, number);
}

// A autorização do macOS vale para o programa inteiro e fica nos ajustes do sistema.
void Computer::setRememberScreen(bool /*on*/) {}
void Computer::forget(std::int32_t /*number*/) {}

} // namespace md
