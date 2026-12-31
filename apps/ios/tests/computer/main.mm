// Computador de ensaio: o motor do MultiDisplay Host com uma tela que só existe como desenho. Nada da área
// de trabalho é lido nem mudado, e só programas deste mesmo Mac o alcançam. tools/ios.sh o deixa no ar
// enquanto o aplicativo se conecta a ele e, depois, confere o que ele contou na saída.
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <format>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <numbers>
#include <optional>
#include <span>
#include <string>
#include <thread>
#include <utility>

#import <CoreGraphics/CoreGraphics.h>
#import <CoreText/CoreText.h>
#import <CoreVideo/CoreVideo.h>
#import <Foundation/Foundation.h>
#import <VideoToolbox/VideoToolbox.h>

#include "cf_ref.hpp"
#include "encoded_frame.hpp"
#include "md/core/clock.hpp"
#include "md/core/log.hpp"
#include "md/host/engine.hpp"
#include "md/transport/socket.hpp"

namespace {

using md::Feature;
using md::Micros;
using md::PointF;
using md::Size;
using md::ios::CfRef;

// Suficiente para ver movimento, e leve para um Mac sem placa de vídeo, que ainda roda o simulador.
constexpr int kFps = 30;
const md::Endpoint kPlace{"127.0.0.1", 47800};

// Uma linha por novidade, sem nada sobre quem se conectou.
void tell(const std::string& news) {
    std::puts(news.c_str());
    std::fflush(stdout);
}

// Repete uma tarefa em uma fila própria enquanto existir.
class Metronome {
  public:
    Metronome(std::chrono::nanoseconds interval, std::function<void()> task)
        : queue_(dispatch_queue_create("br.multidisplay.ensaio", DISPATCH_QUEUE_SERIAL)),
          timer_(dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, queue_)) {
        dispatch_source_set_timer(timer_, DISPATCH_TIME_NOW,
                                  static_cast<std::uint64_t>(interval.count()), 0);
        dispatch_source_set_event_handler(timer_, ^{
          @autoreleasepool {
              task();
          }
        });
        dispatch_resume(timer_);
    }
    ~Metronome() {
        dispatch_source_cancel(timer_);
        // A volta que já começou ainda usa o dono deste objeto.
        dispatch_sync(queue_, ^{
                      });
    }
    Metronome(const Metronome&) = delete;
    Metronome& operator=(const Metronome&) = delete;

  private:
    const dispatch_queue_t queue_;
    const dispatch_source_t timer_;
};

// O degradê da marca com o tamanho da imagem escrito, uma bola que não para e um círculo sob cada dedo.
void draw(CGContextRef canvas, Size size, double seconds,
          const std::map<std::uint8_t, PointF>& fingers, CGColorSpaceRef colors) {
    const double unit = std::min(size.width, size.height) / 20.0;
    const auto circle = [&](PointF center, double radius) {
        return CGRectMake(center.x * size.width - radius, center.y * size.height - radius,
                          radius * 2, radius * 2);
    };
    // O Core Graphics conta as linhas de baixo para cima, e o toque, de cima para baixo.
    CGContextTranslateCTM(canvas, 0, size.height);
    CGContextScaleCTM(canvas, 1, -1);

    constexpr std::array<CGFloat, 8> kBrand{0.027, 0.357, 1.0, 1.0, 0.0, 0.780, 0.918, 1.0};
    const CfRef<CGGradientRef> gradient(
        CGGradientCreateWithColorComponents(colors, kBrand.data(), nullptr, 2));
    CGContextDrawLinearGradient(canvas, gradient.get(), CGPointZero, CGPointMake(size.width, 0), 0);

    CGContextSetRGBFillColor(canvas, 1, 1, 1, 1);
    CGContextFillEllipseInRect(
        canvas, circle({0.5 + 0.4 * std::cos(seconds), 0.5 + 0.4 * std::sin(seconds)}, unit));

    // De cabeça para baixo ou espelhada, a imagem se denuncia pelo texto.
    NSAttributedString* const label = [[NSAttributedString alloc]
        initWithString:[NSString stringWithFormat:@"%d × %d", size.width, size.height]
            attributes:@{
                (__bridge id)kCTFontAttributeName : CFBridgingRelease(
                    CTFontCreateWithName(CFSTR("Helvetica-Bold"), unit * 2, nullptr)),
                (__bridge id)kCTForegroundColorFromContextAttributeName : @YES,
            }];
    const CfRef<CTLineRef> line(
        CTLineCreateWithAttributedString((__bridge CFAttributedStringRef)label));
    CGContextSetTextMatrix(canvas, CGAffineTransformMakeScale(1, -1));
    CGContextSetTextPosition(canvas, unit * 2, unit * 4);
    CTLineDraw(line.get(), canvas);

    CGContextSetRGBStrokeColor(canvas, 1, 1, 1, 1);
    CGContextSetLineWidth(canvas, unit / 4);
    for (const auto& [id, position] : fingers) {
        CGContextStrokeEllipseInRect(canvas, circle(position, unit * 1.5));
    }
}

// A segunda tela do aparelho. O motor chama de uma thread, e a imagem sai de outra.
class Screen final : public md::VirtualScreen, private md::TouchInjector {
  public:
    explicit Screen(Events events) : events_(std::move(events)) { events_.opened(); }
    ~Screen() override { stop(); }

    void start(const md::ScreenStream& stream) override {
        stop();
        setVideo(stream.video, stream.fps);
        setBitrate(stream.bitrate);
        requestKeyframe();
        metronome_ = std::make_unique<Metronome>(std::chrono::nanoseconds{1'000'000'000} / kFps,
                                                 [this] { step(); });
    }
    void stop() override { metronome_.reset(); }
    void setVideo(Size video, std::int32_t /*fps*/) override {
        const std::lock_guard lock(mutex_);
        video_ = video;
    }
    void setBitrate(std::uint32_t bps) override {
        const std::lock_guard lock(mutex_);
        bitrate_ = bps;
    }
    void requestKeyframe() override { keyframe_ = true; }
    [[nodiscard]] double encodeLoad() const override { return load_; }

    [[nodiscard]] md::TouchInjector* touch() override { return this; }
    void arrange(const md::Placement& placement) override {
        events_.arranged({"ensaio", placement, placement});
    }
    [[nodiscard]] std::optional<md::Placement> placement() override { return std::nullopt; }

  private:
    void down(std::uint8_t id, PointF position) override {
        const std::lock_guard lock(mutex_);
        fingers_[id] = position;
        if (fingers_.size() <= most_) return;
        most_ = fingers_.size();
        tell(std::format("dedos: {}", most_));
    }
    void move(std::uint8_t id, PointF position) override {
        const std::lock_guard lock(mutex_);
        fingers_[id] = position;
    }
    void up(std::uint8_t id) override {
        const std::lock_guard lock(mutex_);
        fingers_.erase(id);
    }
    void cancel(std::uint8_t id) override { up(id); }
    void frame() override {}

    // Falso quando este Mac não codifica vídeo.
    bool open(Size video) {
        NSDictionary* const source = @{
            (__bridge id)kCVPixelBufferPixelFormatTypeKey : @(kCVPixelFormatType_32BGRA),
            (__bridge id)kCVPixelBufferIOSurfacePropertiesKey : @{},
        };
        VTCompressionSessionRef created = nullptr;
        const OSStatus status = VTCompressionSessionCreate(
            nullptr, video.width, video.height, kCMVideoCodecType_H264, nullptr,
            (__bridge CFDictionaryRef)source, nullptr, nullptr, nullptr, &created);
        encoder_.reset(created);
        if (status != noErr) {
            md::log::error("ensaio", "o codificador não abriu ({})", status);
            return false;
        }
        NSDictionary* const settings = @{
            (__bridge id)kVTCompressionPropertyKey_RealTime : @YES,
            (__bridge id)kVTCompressionPropertyKey_AllowFrameReordering : @NO,
            (__bridge id)kVTCompressionPropertyKey_ExpectedFrameRate : @(kFps),
            (__bridge id)kVTCompressionPropertyKey_ProfileLevel :
                (__bridge id)kVTProfileLevel_H264_Baseline_AutoLevel,
        };
        VTSessionSetProperties(created, (__bridge CFDictionaryRef)settings);
        encoding_ = video;
        rate_ = 0;
        return true;
    }

    // Desenha, codifica e entrega um quadro.
    void step() {
        if (events_.congested()) return;
        const Micros started = md::SteadyClock::instance().now();
        Size video;
        std::uint32_t bitrate = 0;
        std::map<std::uint8_t, PointF> fingers;
        {
            const std::lock_guard lock(mutex_);
            video = video_;
            bitrate = bitrate_;
            fingers = fingers_;
        }
        if (encoding_ != video && !open(video)) return events_.closed(md::Reason::Unsupported);
        if (std::exchange(rate_, bitrate) != bitrate) {
            VTSessionSetProperty(encoder_.get(), kVTCompressionPropertyKey_AverageBitRate,
                                 (__bridge CFNumberRef) @(bitrate));
        }

        CVPixelBufferRef created = nullptr;
        CVPixelBufferPoolCreatePixelBuffer(
            nullptr, VTCompressionSessionGetPixelBufferPool(encoder_.get()), &created);
        const CfRef<CVPixelBufferRef> image(created);
        if (!image) return;
        CVPixelBufferLockBaseAddress(created, 0);
        {
            const CfRef<CGColorSpaceRef> colors(CGColorSpaceCreateWithName(kCGColorSpaceSRGB));
            const CfRef<CGContextRef> canvas(CGBitmapContextCreate(
                CVPixelBufferGetBaseAddress(created), CVPixelBufferGetWidth(created),
                CVPixelBufferGetHeight(created), 8, CVPixelBufferGetBytesPerRow(created),
                colors.get(),
                static_cast<std::uint32_t>(kCGImageAlphaPremultipliedFirst) |
                    static_cast<std::uint32_t>(kCGBitmapByteOrder32Little)));
            draw(canvas.get(), video, static_cast<double>(started.count()) / 1e6, fingers,
                 colors.get());
        }
        CVPixelBufferUnlockBaseAddress(created, 0);

        const CMTime time = CMTimeMake(started.count(), 1'000'000);
        NSDictionary* const options =
            keyframe_.exchange(false)
                ? @{(__bridge id)kVTEncodeFrameOptionKey_ForceKeyFrame : @YES}
                : nil;
        VTCompressionSessionEncodeFrameWithOutputHandler(
            encoder_.get(), created, time, kCMTimeInvalid, (__bridge CFDictionaryRef)options,
            nullptr, ^(OSStatus status, VTEncodeInfoFlags /*flags*/, CMSampleBufferRef sample) {
              if (status != noErr || sample == nullptr) {
                  return md::log::warn("ensaio", "o codificador perdeu um quadro ({})", status);
              }
              md::ios::EncodedFrame encoded = md::ios::readFrame(sample);
              if (encoded.annexB.empty()) return;
              events_.frame(std::move(encoded.annexB), started, encoded.keyframe);
            });
        VTCompressionSessionCompleteFrames(encoder_.get(), time);
        const Micros spent = md::SteadyClock::instance().now() - started;
        load_ = static_cast<double>(spent.count()) / 1e6 * kFps;
    }

    const Events events_;
    std::atomic<bool> keyframe_{true};
    std::atomic<double> load_{0.0};

    std::mutex mutex_;
    Size video_;
    std::uint32_t bitrate_ = 0;
    std::map<std::uint8_t, PointF> fingers_;
    std::size_t most_ = 0; // quantos dedos já houve de uma vez

    // Só a fila da imagem usa o que vem abaixo.
    CfRef<VTCompressionSessionRef> encoder_;
    Size encoding_; // com que `encoder_` foi aberto
    std::uint32_t rate_ = 0;

    std::unique_ptr<Metronome> metronome_; // por último: usa os anteriores
};

// Um som contínuo e baixo, para o aparelho ter o que tocar.
class Speakers final : public md::AudioDevice {
  public:
    explicit Speakers(std::function<void(std::span<const float>)> sink)
        : metronome_(std::chrono::milliseconds{10}, [this, sink = std::move(sink)] {
              std::array<float, 960> block{}; // 10 ms em estéreo
              for (std::size_t i = 0; i < block.size(); i += 2) {
                  block[i] = block[i + 1] = static_cast<float>(0.1 * std::sin(phase_));
                  phase_ =
                      std::fmod(phase_ + 440 * 2 * std::numbers::pi / 48'000, 2 * std::numbers::pi);
              }
              sink(block);
          }) {}

    void setActive(bool active) override {
        if (active) tell("som");
    }

  private:
    double phase_ = 0.0;
    Metronome metronome_; // por último: usa o anterior
};

class Computer final : public md::HostPlatform {
  public:
    [[nodiscard]] md::HostAbilities abilities() override {
        md::HostAbilities offered;
        for (const Feature feature : {Feature::Screen, Feature::Touch, Feature::Playback}) {
            offered.available[md::index(feature)] = true;
        }
        offered.speakers = {"Som do ensaio", "ensaio"};
        offered.screen = "ensaio";
        offered.encoder = "VideoToolbox";
        return offered;
    }
    [[nodiscard]] bool intact() override { return true; }
    [[nodiscard]] std::unique_ptr<md::VirtualScreen>
    openScreen(bool /*withTouch*/, md::VirtualScreen::Events events) override {
        return std::make_unique<Screen>(std::move(events));
    }
    [[nodiscard]] std::unique_ptr<md::AudioDevice>
    openSpeakers(std::function<void(std::span<const float>)> sink) override {
        return std::make_unique<Speakers>(std::move(sink));
    }
    // O simulador não tem câmera, e o microfone dele dependeria de uma resposta na tela do Mac.
    [[nodiscard]] std::unique_ptr<md::AudioDevice>
    openMicrophone(std::function<void(std::span<float>)> /*source*/) override {
        return nullptr;
    }
    [[nodiscard]] std::unique_ptr<md::CameraOutput>
    openCamera(md::CameraOutput::Events /*events*/) override {
        return nullptr;
    }
};

} // namespace

int main() {
    std::mutex mutex;
    md::HostSnapshot latest;
    md::HostSettings settings;
    settings.displayName = "Computador de ensaio";
    settings.maxShortSide = 800;
    // Nada é gravado: cada ensaio começa com uma identidade nova e sem conhecer ninguém.
    md::HostEngine engine(md::HostEngine::Config{
        *md::Identity::create(), "[]", [](const std::string&) { return true; }, settings,
        [](std::int32_t) { return std::make_shared<Computer>(); }, [](const md::HostSettings&) {},
        [&](const md::HostSnapshot& snapshot) {
            const std::lock_guard lock(mutex);
            latest = snapshot;
        },
        [](std::int32_t) {}});
    const auto listener =
        md::TcpListener::open(kPlace, {}, [&](auto channel, const std::string& peer) {
            engine.accept({std::move(channel), md::RouteKind::Lan, kPlace.address, peer});
        });
    if (!listener) return 1;
    tell("pronto");

    // Faz o papel de quem está no computador: deixa o pareamento aberto e diz sim a tudo. Termina quando
    // tools/ios.sh o encerra.
    for (bool shown = false; true; std::this_thread::sleep_for(std::chrono::milliseconds{100})) {
        md::HostSnapshot now;
        {
            const std::lock_guard lock(mutex);
            now = latest;
        }
        if (now.pairing.asking) {
            engine.answerPairing(true);
        } else if (!now.pairing.open) {
            engine.openPairing(kPlace);
        }
        for (const md::SessionSnapshot& session : now.sessions) {
            const auto device = engine.session(*md::fingerprintFromHex(session.deviceId));
            if (device && !session.approvals.empty()) device->answerApproval(Feature::Touch, true);
            // O atraso só existe depois que o aparelho mostrou um quadro.
            if (!shown && session.metrics.latencyMs > 0) {
                shown = true;
                tell("imagem");
            }
        }
    }
}
