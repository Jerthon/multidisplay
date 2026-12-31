#import "MDDeviceEngine.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>
#include <os/log.h>

#include "audio_devices.hpp"
#include "encoded_frame.hpp"
#include "md/core/clock.hpp"
#include "md/core/log.hpp"
#include "md/device/engine.hpp"
#include "md/transport/pairing.hpp"
#include "screen_player.hpp"

namespace {

using md::Feature;
using md::Micros;
using md::Reason;

std::string toText(NSData* data) {
    return {static_cast<const char*>(data.bytes), data.length};
}
std::string toText(NSString* text) {
    return text.UTF8String;
}
NSData* toData(const std::string& text) {
    return [[NSData alloc] initWithBytes:text.data() length:text.size()];
}

// O motor nunca registra nomes, endereços, códigos nem conteúdo, e por isso o texto pode ficar legível.
void writeLog(md::log::Level level, std::string_view component, std::string_view message) {
    static const os_log_t logger = os_log_create("br.multidisplay.ios", "motor");
    constexpr std::array kTypes{OS_LOG_TYPE_DEBUG, OS_LOG_TYPE_INFO, OS_LOG_TYPE_DEFAULT,
                                OS_LOG_TYPE_ERROR};
    const std::string line = std::string(component) + ": " + std::string(message);
    os_log_with_type(logger, kTypes[static_cast<std::size_t>(level)], "%{public}s", line.c_str());
}

// O relógio da câmera para quando o aparelho dorme, e o do motor não. A idade do quadro vale nos dois.
Micros capturedAt(CMSampleBufferRef frame) {
    const CMTime age = CMTimeSubtract(CMClockGetTime(CMClockGetHostTimeClock()),
                                      CMSampleBufferGetPresentationTimeStamp(frame));
    const CMTime rounded = CMTimeConvertScale(age, 1'000'000, kCMTimeRoundingMethod_Default);
    return md::SteadyClock::instance().now() - std::max(Micros{rounded.value}, Micros{0});
}

// Liga o motor ao iOS: vídeo e som ficam nesta camada; câmera, permissões e interface são avisadas no Swift.
class Bridge final : private md::DevicePlatform {
  public:
    Bridge(id<MDEngineListener> listener, md::Identity identity, std::string name,
           std::string trusted, BOOL (^saveTrusted)(NSData*));
    ~Bridge() override;

    [[nodiscard]] md::DeviceEngine& engine() { return *engine_; }
    [[nodiscard]] md::ios::ScreenPlayer& screen() { return *screen_; }
    [[nodiscard]] md::ios::AudioDevices& audio() { return *audio_; }

  private:
    void snapshotChanged(const md::DeviceSnapshot& snapshot) override;
    void screenConfigured(const md::msg::ScreenConfig& config) override;
    void screenFrame(md::Message&& frame) override;
    void screenStopped() override;
    void cameraPlanned(const std::optional<md::CameraPlan>& plan) override;
    void cameraKeyframeNeeded() override;
    void audioPlanned(bool playback, bool microphone) override;

    void notify(void (^action)(id<MDEngineListener> listener));

    // Quem escuta é dono do motor.
    __weak id<MDEngineListener> const listener_;
    std::unique_ptr<md::ios::ScreenPlayer> screen_;
    std::unique_ptr<md::ios::AudioDevices> audio_;
    std::unique_ptr<md::DeviceEngine> engine_;
};

Bridge::Bridge(id<MDEngineListener> listener, md::Identity identity, std::string name,
               std::string trusted, BOOL (^saveTrusted)(NSData*))
    : listener_(listener) {
    md::ios::ScreenPlayer::Hooks display;
    display.picture = [this](md::ios::Picture value) {
        notify(^(id<MDEngineListener> target) {
          [target pictureChanged:static_cast<MDPicture>(value)];
        });
    };
    display.presented = [this](std::uint64_t captureUs, Micros presented) {
        engine_->framePresented(captureUs, presented);
    };
    display.keyframeNeeded = [this] { engine_->requestScreenKeyframe(); };
    screen_ = std::make_unique<md::ios::ScreenPlayer>(std::move(display));

    md::DeviceEngine::Config config{std::move(identity), std::move(name), std::move(trusted),
                                    [saveTrusted](const std::string& json) {
                                        @autoreleasepool {
                                            return saveTrusted(toData(json)) == YES;
                                        }
                                    }};
    // make_unique não enxerga a base privada DevicePlatform.
    engine_.reset(new md::DeviceEngine(std::move(config), *this));

    md::ios::AudioDevices::Hooks sound;
    sound.playbackLost = [this](Reason reason) { engine_->interrupted(Feature::Playback, reason); };
    sound.microphoneLost = [this](Reason reason) {
        engine_->interrupted(Feature::Microphone, reason);
    };
    audio_ = std::make_unique<md::ios::AudioDevices>(engine_->playback(), engine_->microphone(),
                                                     std::move(sound));
}

Bridge::~Bridge() {
    // Primeiro param as filas de mídia, que usam o motor; o motor ainda avisa a plataforma ao encerrar a
    // sessão, e por isso os objetos só são destruídos depois dele.
    audio_->close();
    screen_->close();
    engine_.reset();
}

void Bridge::notify(void (^action)(id<MDEngineListener> listener)) {
    @autoreleasepool {
        const __weak id<MDEngineListener> weak = listener_;
        dispatch_async(dispatch_get_main_queue(), ^{
          const id<MDEngineListener> listener = weak;
          if (listener != nil) action(listener);
        });
    }
}

void Bridge::snapshotChanged(const md::DeviceSnapshot& snapshot) {
    NSData* const json = toData(toJson(snapshot));
    notify(^(id<MDEngineListener> listener) {
      [listener stateChanged:json];
    });
}

void Bridge::screenConfigured(const md::msg::ScreenConfig& config) {
    screen_->configure(config);
}

void Bridge::screenFrame(md::Message&& frame) {
    screen_->push(std::move(frame));
}

void Bridge::screenStopped() {
    screen_->stop();
}

void Bridge::cameraPlanned(const std::optional<md::CameraPlan>& plan) {
    if (!plan) {
        return notify(^(id<MDEngineListener> listener) {
          [listener cameraClosed];
        });
    }
    const md::CameraPlan next = *plan;
    notify(^(id<MDEngineListener> listener) {
      [listener cameraPlanned:next.epoch
                        width:next.video.width
                       height:next.video.height
                          fps:next.fps
                      bitrate:static_cast<std::int32_t>(next.bitrate)
                        front:next.front];
    });
}

void Bridge::cameraKeyframeNeeded() {
    notify(^(id<MDEngineListener> listener) {
      [listener cameraKeyframeNeeded];
    });
}

void Bridge::audioPlanned(bool playback, bool microphone) {
    // Sem a permissão do iOS, abrir o microfone faria a pergunta do sistema fora de hora. A função para sem se
    // desmarcar, e a interface pede a permissão de novo.
    const bool permitted = [AVCaptureDevice authorizationStatusForMediaType:AVMediaTypeAudio] ==
                           AVAuthorizationStatusAuthorized;
    audio_->apply(playback, microphone && permitted);
    if (microphone && !permitted) engine_->interrupted(Feature::Microphone, Reason::None);
}

} // namespace

@implementation MDDeviceEngine {
    std::unique_ptr<Bridge> _bridge;
}

+ (void)initialize {
    if (self == MDDeviceEngine.class) md::log::setSink(&writeLog);
}

+ (nullable NSData*)createIdentity {
    const auto identity = md::Identity::create();
    if (!identity) return nil;
    std::string pem = identity->secretPem();
    NSData* const data = toData(pem);
    md::wipe(pem);
    return data;
}

+ (BOOL)isInvite:(NSString*)text {
    return md::Invite::parse(toText(text)).has_value();
}

- (nullable instancetype)initWithListener:(id<MDEngineListener>)listener
                                   secret:(NSData*)secret
                                     name:(NSString*)name
                                  trusted:(NSData*)trusted
                              saveTrusted:(BOOL (^)(NSData* json))saveTrusted {
    self = [super init];
    if (self == nil) return nil;
    std::string pem = toText(secret);
    std::optional<md::Identity> identity = md::Identity::fromSecretPem(pem);
    md::wipe(pem);
    if (!identity) return nil;
    _bridge = std::make_unique<Bridge>(listener, std::move(*identity), toText(name),
                                       toText(trusted), saveTrusted);
    return self;
}

// ---- Conexão ----

- (BOOL)connectAddress:(NSString*)address allowPairing:(BOOL)allowPairing {
    const auto endpoint = md::Endpoint::parse(toText(address));
    // O produto só funciona na rede local; um endereço público é sempre engano ou armadilha.
    if (!endpoint || !md::isLocalAddress(endpoint->address)) return NO;
    _bridge->engine().connect(*endpoint, allowPairing);
    return YES;
}

- (void)connectInvite:(NSString*)invite {
    if (const auto parsed = md::Invite::parse(toText(invite))) _bridge->engine().connect(*parsed);
}

- (void)standBy:(NSData*)hosts {
    std::vector<md::KnownHost> known;
    for (const auto& item : nlohmann::json::parse(toText(hosts))) {
        const auto id = md::fingerprintFromHex(item.at("id").get<std::string>());
        const auto address = md::Endpoint::parse(item.at("address").get<std::string>());
        if (id && address && md::isLocalAddress(address->address)) {
            known.push_back({*id, *address});
        }
    }
    _bridge->engine().standBy(std::move(known));
}

- (void)disconnect {
    _bridge->engine().disconnect();
}

- (void)answerPairing:(BOOL)accepted {
    _bridge->engine().answerPairing(accepted);
}

- (void)forget:(NSString*)host {
    if (const auto id = md::fingerprintFromHex(toText(host))) _bridge->engine().forget(*id);
}

- (void)askAgain:(NSString*)host {
    if (const auto id = md::fingerprintFromHex(toText(host))) _bridge->engine().askAgain(*id);
}

- (NSData*)trustedHosts {
    nlohmann::json list = nlohmann::json::array();
    for (const md::TrustedPeer& peer : _bridge->engine().trustedHosts()) {
        nlohmann::json allowed = nlohmann::json::array();
        for (const Feature sensor : {Feature::Microphone, Feature::Camera}) {
            const md::Choice& choice = peer.choices[md::index(sensor)];
            if (choice.allowed || choice.wanted == true) allowed.push_back(md::toString(sensor));
        }
        list.push_back({{"id", md::toHex(peer.id)}, {"name", peer.name}, {"allowed", allowed}});
    }
    return toData(list.dump());
}

// ---- Funções ----

- (void)setFeature:(NSString*)feature on:(BOOL)on {
    if (const auto known = md::featureFromString(toText(feature))) {
        _bridge->engine().setFeature(*known, on);
    }
}

- (void)answerApproval:(NSString*)feature approved:(BOOL)approved {
    if (const auto known = md::featureFromString(toText(feature))) {
        _bridge->engine().answerApproval(*known, approved);
    }
}

- (void)interrupted:(NSString*)feature reason:(NSString*)reason {
    const auto known = md::featureFromString(toText(feature));
    const auto cause = md::reasonFromString(toText(reason));
    if (known && cause) _bridge->engine().interrupted(*known, *cause);
}

- (void)stopSharing {
    _bridge->engine().stopSharing();
}

- (void)setCameraFront:(BOOL)front maxHeight:(int32_t)maxHeight {
    _bridge->engine().setCameraPreference({static_cast<bool>(front), maxHeight});
}

- (void)setProfile:(NSString*)profile {
    if (const auto known = md::qualityProfileFromString(toText(profile))) {
        _bridge->engine().setProfile(*known);
    }
}

// ---- Situação do aparelho ----

- (void)setDisplayName:(NSString*)name {
    _bridge->engine().setDisplayName(toText(name));
}

- (void)setCapabilities:(MDCapabilities)capabilities {
    md::msg::DeviceCapabilities known;
    known.panel = {capabilities.panelWidth, capabilities.panelHeight};
    known.densityDpi = capabilities.densityDpi;
    known.refreshHz = capabilities.refreshHz;
    known.maxTouches = capabilities.maxTouches;
    // Todo aparelho com iOS 16 tem os dois em hardware.
    known.decoder = {
        {capabilities.decoderWidth, capabilities.decoderHeight}, capabilities.decoderFps, true};
    known.encoder = {
        {capabilities.encoderWidth, capabilities.encoderHeight}, capabilities.encoderFps, true};
    known.frontCamera = capabilities.frontCamera;
    known.backCamera = capabilities.backCamera;
    known.microphone = capabilities.microphone;
    _bridge->engine().setCapabilities(known);
}

- (void)setForeground:(BOOL)foreground {
    _bridge->engine().setForeground(foreground);
}

- (void)setPanelWidth:(int32_t)width height:(int32_t)height densityDpi:(int32_t)densityDpi {
    _bridge->engine().setPanel({width, height}, densityDpi);
    _bridge->engine().setView({width, height});
}

- (void)setThermal:(int32_t)status {
    _bridge->engine().setThermal(status);
}

// ---- Tela, toque, som e câmera ----

- (void)setLayer:(nullable AVSampleBufferDisplayLayer*)layer {
    _bridge->screen().setLayer(layer);
}

- (void)touch:(MDTouchPhase)phase contacts:(const MDContact*)contacts count:(NSInteger)count {
    std::vector<md::TouchSample> samples;
    for (NSInteger i = 0; i < count; ++i) {
        samples.push_back({contacts[i].identifier,
                           static_cast<md::TouchPhase>(phase),
                           {contacts[i].x, contacts[i].y}});
    }
    _bridge->engine().touch(std::move(samples));
}

- (void)cancelTouch {
    _bridge->engine().cancelTouch();
}

- (void)setVolume:(float)volume {
    _bridge->audio().setVolume(volume);
}

- (void)setCameraRotation:(int32_t)degrees {
    _bridge->engine().setCameraRotation(degrees);
}

- (void)sendCamera:(CMSampleBufferRef)frame epoch:(uint32_t)epoch {
    md::ios::EncodedFrame encoded = md::ios::readFrame(frame);
    if (encoded.annexB.empty()) return;
    (void)_bridge->engine().sendCameraFrame(epoch, std::move(encoded.annexB), capturedAt(frame),
                                            encoded.keyframe);
}

@end
