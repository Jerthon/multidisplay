#include <atomic>
#include <format>
#include <mutex>
#include <string>
#include <utility>

#include "desktop.hpp"
#include "layout.hpp"
#include "loopback.hpp"
#include "md/core/log.hpp"
#include "md/linux/pipewire_nodes.hpp"
#include "md/linux/portal.hpp"
#include "md/linux/vault.hpp"
#include "md/linux/video.hpp"
#include "md/system/computer.hpp"
#include "screen.hpp"

namespace md {
namespace {

// Quem pergunta é o motor da sessão, que não pode parar: som e conexão não dependem do portal.
constexpr Micros kPortalPatience{1'500'000};

layout::Environment environmentInUse() {
    if (runningOn("KDE")) return {layout::kde::read, layout::kde::apply, false};
    if (runningOn("GNOME")) return {layout::gnome::read, layout::gnome::apply, true};
    return {};
}

// O primeiro aparelho fica com os nomes sem número, que são os de quem só tem um. O número não muda,
// para que a escolha feita em cada programa continue valendo.
DeviceName named(std::string label, std::string node, std::int32_t number) {
    if (number == 1) return {std::move(label), std::move(node)};
    return {std::format("{} {}", label, number), std::format("{}.{}", node, number)};
}
// Mantém vivo um dispositivo de som do PipeWire.
template <class Device>
class AudioHolder final : public AudioDevice {
  public:
    explicit AudioHolder(std::unique_ptr<Device> device) : device_(std::move(device)) {}

  private:
    std::unique_ptr<Device> device_;
};

// Decodifica a câmera do aparelho e a publica no PipeWire e, se houver, no V4L2.
class LinuxCamera final : public CameraOutput {
  public:
    LinuxCamera(std::unique_ptr<VirtualCamera> output, std::string label, const VideoCodec& codec,
                Events events)
        : codec_(codec), label_(std::move(label)), events_(std::move(events)),
          output_(std::move(output)), loopback_(openLoopback()) {
        blank();
    }
    ~LinuxCamera() override { setOpen(false); }

    void setOpen(bool open) override {
        // Parar o decodificador espera a thread dele. Sob a trava, isso seguraria também a da rede.
        std::unique_ptr<CameraDecoder> old;
        {
            const std::lock_guard lock(mutex_);
            old = std::move(decoder_);
        }
        old.reset();
        blank();
        if (!open) return;
        // A pessoa pode ter criado o dispositivo depois de conectar o aparelho.
        if (!loopback_) loopback_ = openLoopback();
        broken_ = false;
        auto decoder = CameraDecoder::start(
            codec_, VirtualCamera::kSize,
            [this](std::span<const std::uint8_t> frame) { show(frame); }, [this] { fail(); });
        if (!decoder) return fail();
        const std::lock_guard lock(mutex_);
        decoder_ = std::move(decoder);
        decoder_->setRotation(rotation_);
    }
    void setRotation(Rotation rotation) override {
        const std::lock_guard lock(mutex_);
        rotation_ = rotation;
        if (decoder_) decoder_->setRotation(rotation);
    }
    void push(BytesView annexB) override {
        bool dropped = false;
        {
            const std::lock_guard lock(mutex_);
            dropped = decoder_ && !decoder_->push(annexB);
        }
        if (dropped && !broken_) events_.keyframeNeeded();
    }
    [[nodiscard]] bool inUse() const override { return output_->inUse(); }

  private:
    [[nodiscard]] std::unique_ptr<LoopbackCamera> openLoopback() const {
        return LoopbackCamera::open(label_, VirtualCamera::kSize, VirtualCamera::kFps);
    }
    void show(std::span<const std::uint8_t> frame) {
        output_->show(frame);
        if (loopback_) loopback_->write(frame);
    }
    // Uma falha só costuma render vários avisos do GStreamer, e quem trata dela precisa de um.
    void fail() {
        if (!broken_.exchange(true)) events_.failed();
    }
    // A última imagem da pessoa nunca fica congelada.
    void blank() {
        output_->clear();
        if (loopback_) loopback_->write(VirtualCamera::neutralFrame());
    }

    const VideoCodec codec_;
    const std::string label_; // o nome que os programas veem
    const Events events_;
    std::atomic<bool> broken_{false};
    std::unique_ptr<VirtualCamera> output_;
    std::unique_ptr<LoopbackCamera> loopback_;
    std::mutex mutex_;
    Rotation rotation_ = Rotation::None;
    std::unique_ptr<CameraDecoder> decoder_;
};

// O que é de um aparelho só.
class LinuxPlatform final : public HostPlatform {
  public:
    LinuxPlatform(ScreenCommon& screens, const std::optional<VideoCodec>& decoder,
                  std::int32_t number)
        : screens_(screens), decoder_(decoder), number_(number),
          speakers_(named("MultiDisplay Speakers", "multidisplay.speakers", number)),
          microphone_(named("MultiDisplay Microphone", "multidisplay.microphone", number)),
          camera_(named(LoopbackCamera::kLabel, "multidisplay.camera", number)) {}

    // Refeito a cada conexão: o PipeWire e o portal podem ter reiniciado desde a última.
    [[nodiscard]] HostAbilities abilities() override {
        if (!pipewire_ || !pipewire_->alive()) pipewire_ = PipeWireHost::connect();
        if (const auto answer = queryPortal(kPortalPatience)) {
            portal_ = *answer;
        } else {
            log::warn("plataforma",
                      "o portal do sistema não respondeu; vale o que ele disse antes");
        }
        HostAbilities result;
        const auto set = [&](Feature feature, bool value) {
            result.available[index(feature)] = value;
        };
        const std::optional<VideoCodec>& encoder = screens_.codec;
        set(Feature::Screen, portal_.virtualScreen && encoder.has_value());
        set(Feature::Touch, portal_.touch);
        set(Feature::Playback, pipewire_ != nullptr);
        set(Feature::Microphone, pipewire_ != nullptr);
        set(Feature::Camera, pipewire_ != nullptr && decoder_.has_value());
        result.speakers = speakers_;
        result.microphone = microphone_;
        result.camera = camera_;
        result.screen = screenAlias(number_);
        result.encoder = encoder ? encoder->label : "";
        result.placement = Computer::canArrange();
        return result;
    }

    [[nodiscard]] bool intact() override {
        if (pipewire_) return pipewire_->alive();
        pipewire_ = PipeWireHost::connect();
        return pipewire_ == nullptr;
    }

    [[nodiscard]] std::unique_ptr<VirtualScreen> openScreen(bool withTouch,
                                                            VirtualScreen::Events events) override {
        if (!screens_.codec) return nullptr;
        return std::make_unique<LinuxScreen>(screens_, number_, withTouch, std::move(events));
    }

    [[nodiscard]] std::unique_ptr<AudioDevice>
    openSpeakers(std::function<void(std::span<const float>)> sink) override {
        auto device = VirtualSpeakers::create(pipewire_, speakers_, std::move(sink));
        if (!device) return nullptr;
        return std::make_unique<AudioHolder<VirtualSpeakers>>(std::move(device));
    }

    [[nodiscard]] std::unique_ptr<AudioDevice>
    openMicrophone(std::function<void(std::span<float>)> source) override {
        auto device = VirtualMicrophone::create(pipewire_, microphone_, std::move(source));
        if (!device) return nullptr;
        return std::make_unique<AudioHolder<VirtualMicrophone>>(std::move(device));
    }

    [[nodiscard]] std::unique_ptr<CameraOutput> openCamera(CameraOutput::Events events) override {
        auto device = VirtualCamera::create(pipewire_, camera_);
        if (!device) return nullptr;
        return std::make_unique<LinuxCamera>(std::move(device), camera_.label, *decoder_,
                                             std::move(events));
    }

  private:
    ScreenCommon& screens_;
    const std::optional<VideoCodec>& decoder_;
    const std::int32_t number_;
    const DeviceName speakers_;
    const DeviceName microphone_;
    const DeviceName camera_;
    std::shared_ptr<PipeWireHost> pipewire_;
    // Última resposta do portal. Antes da primeira, supõe suporte: se não houver, abrir a tela diz.
    PortalSupport portal_{.virtualScreen = true, .touch = true};
};

} // namespace

struct Computer::Impl {
    // Procurar codecs abre a placa de vídeo; basta uma vez por execução.
    const std::optional<VideoCodec> encoder = findEncoder();
    const std::optional<VideoCodec> decoder = findDecoder(encoder);
    ScreenCommon screens{environmentInUse(), encoder};
};

Computer::Computer() : impl_(std::make_unique<Impl>()) {}
Computer::~Computer() = default;

std::string_view Computer::system() {
    return "linux";
}

bool Computer::canArrange() {
    return environmentInUse().read != nullptr;
}

// Só o PipeWire alcança todos quando há também um dispositivo V4L2 com o nome da câmera.
bool Computer::cameraReachesAll(std::int32_t number) {
    return !LoopbackCamera::find(named(LoopbackCamera::kLabel, "", number).label).empty();
}

std::shared_ptr<HostPlatform> Computer::platform(std::int32_t number) {
    return std::make_shared<LinuxPlatform>(impl_->screens, impl_->decoder, number);
}

void Computer::setRememberScreen(bool on) {
    if (impl_->screens.remember.exchange(on) && !on) {
        impl_->screens.desktop.post([] { vault::forgetScreenTokens(); });
    }
}

void Computer::forget(std::int32_t number) {
    impl_->screens.desktop.post([number] { vault::forgetScreenTokens(number); });
}

} // namespace md
