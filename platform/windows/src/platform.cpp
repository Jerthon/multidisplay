#include <format>
#include <optional>
#include <string>
#include <utility>

#include "camera_feed.hpp"
#include "endpoints.hpp"
#include "h264_encoder.hpp"
#include "md/system/computer.hpp"
#include "md/windows/camera_pipe.hpp"
#include "monitor.hpp"
#include "screen.hpp"
#include "sound.hpp"
#include "virtual_camera.hpp"
#include "webcam.hpp"

namespace md {
namespace {

using namespace win;

// A voz do aparelho em um cabo de áudio virtual. O cabo só fica aberto enquanto algum programa ouve o
// microfone: aberto o tempo todo, o computador não adormeceria mais sozinho.
class CableMicrophone final : public AudioDevice {
  public:
    CableMicrophone(VirtualCable cable, std::function<void(std::span<float>)> source)
        : cable_(std::move(cable)), source_(std::move(source)) {}

    void setActive(bool active) override {
        playback_.reset();
        if (!active) return;
        playback_ = std::make_unique<Playback>(cable_.input, WORD{1}, source_,
                                               [output = cable_.output] { return busy(output); });
    }

  private:
    const VirtualCable cable_;
    const std::function<void(std::span<float>)> source_;
    std::unique_ptr<Playback> playback_;
};

// O que é de um aparelho só.
class WindowsPlatform final : public HostPlatform {
  public:
    WindowsPlatform(ScreenCommon& screens, const std::optional<VideoCodec>& decoder,
                    std::int32_t number)
        : screens_(screens), decoder_(decoder), number_(number),
          pipe_(cameraPipe(currentAccount(), number)),
          camera_{number == 1 ? "MultiDisplay Camera"
                              : std::format("MultiDisplay Camera {}", number),
                  narrow(pipe_)} {}

    // Refeito a cada conexão: a pessoa pode ter instalado ou trocado algo desde a última.
    [[nodiscard]] HostAbilities abilities() override {
        HostAbilities result;
        const auto set = [&](Feature feature, bool value) {
            result.available[index(feature)] = value;
        };
        const std::optional<VirtualCable> cable = virtualCable(number_);
        const bool screen = screens_.codec.has_value() && monitorServiceInstalled();
        const bool camera = decoder_.has_value() && VirtualCamera::supported();
        set(Feature::Screen, screen);
        set(Feature::Touch, screen);
        set(Feature::Playback, endpoint({}) != nullptr);
        set(Feature::Microphone, cable.has_value());
        set(Feature::Camera, camera);
        // O aparelho repete o som deste computador, sem ser uma saída a mais.
        result.speakers.node = "default";
        if (cable) result.microphone = {narrow(cable->recorder), narrow(cable->input)};
        if (camera) result.camera = camera_;
        result.screen = screenAlias(number_);
        result.encoder = screens_.codec ? screens_.codec->label : "";
        result.placement = Computer::canArrange();
        return result;
    }

    // Nenhum serviço do Windows leva estes dispositivos embora: cada um se refaz sozinho.
    [[nodiscard]] bool intact() override { return true; }

    [[nodiscard]] std::unique_ptr<VirtualScreen> openScreen(bool withTouch,
                                                            VirtualScreen::Events events) override {
        if (!screens_.codec) return nullptr;
        return std::make_unique<WindowsScreen>(screens_, number_, withTouch, std::move(events));
    }

    [[nodiscard]] std::unique_ptr<AudioDevice>
    openSpeakers(std::function<void(std::span<const float>)> sink) override {
        return std::make_unique<DesktopSound>(std::move(sink));
    }

    [[nodiscard]] std::unique_ptr<AudioDevice>
    openMicrophone(std::function<void(std::span<float>)> source) override {
        std::optional<VirtualCable> cable = virtualCable(number_);
        if (!cable) return nullptr;
        return std::make_unique<CableMicrophone>(std::move(*cable), std::move(source));
    }

    [[nodiscard]] std::unique_ptr<CameraOutput> openCamera(CameraOutput::Events events) override {
        auto feed = CameraFeed::open(pipe_);
        if (!feed) return nullptr;
        return std::make_unique<Webcam>(std::move(feed), camera_.label, pipe_, *decoder_,
                                        std::move(events));
    }

  private:
    ScreenCommon& screens_;
    const std::optional<VideoCodec>& decoder_;
    const std::int32_t number_;
    const std::wstring pipe_;
    const DeviceName camera_;
};

} // namespace

struct Computer::Impl {
    // Procurar codecs abre a placa de vídeo; basta uma vez por execução.
    const std::optional<VideoCodec> decoder = win::decoder();
    ScreenCommon screens{findEncoder()};
};

Computer::Computer() : impl_(std::make_unique<Impl>()) {}
Computer::~Computer() = default;

std::string_view Computer::system() {
    return "windows";
}

bool Computer::canArrange() {
    return true;
}

bool Computer::cameraReachesAll(std::int32_t /*number*/) {
    return true;
}

std::shared_ptr<HostPlatform> Computer::platform(std::int32_t number) {
    return std::make_shared<WindowsPlatform>(impl_->screens, impl_->decoder, number);
}

// O Windows não pergunta nada antes de mostrar uma tela: não há o que lembrar nem o que esquecer.
void Computer::setRememberScreen(bool /*on*/) {}
void Computer::forget(std::int32_t /*number*/) {}

} // namespace md
