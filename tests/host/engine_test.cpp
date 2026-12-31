// Host e aparelho verdadeiros conversando por TCP, TLS e WebRTC. Só o sistema operacional de cada
// lado é simulado.
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <list>
#include <map>
#include <numbers>

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include "../transport/link_fixture.hpp"
#include "fake_device.hpp"
#include "md/host/engine.hpp"

using namespace md;
using namespace md::test;

namespace {

// Registra o que chegaria à área de trabalho.
struct FakeInjector final : TouchInjector {
    FakeInjector(Observed& o, Micros minimum) : owner(o), gap(minimum) {}
    void down(std::uint8_t id, PointF p) override {
        owner.change([&] {
            downs.emplace_back(id, p);
            taps.push_back(SteadyClock::instance().now());
        });
    }
    void move(std::uint8_t id, PointF p) override {
        owner.change([&] { moves.emplace_back(id, p); });
    }
    void up(std::uint8_t) override {
        owner.change([&] {
            ++ups;
            taps.push_back(SteadyClock::instance().now());
        });
    }
    void cancel(std::uint8_t) override {
        owner.change([&] { ++cancels; });
    }
    void frame() override {}
    [[nodiscard]] bool ready(TouchPhase) const override {
        return taps.empty() || SteadyClock::instance().now() - taps.back() >= gap;
    }

    Observed& owner;
    const Micros gap;
    std::vector<Micros> taps; // instante de cada encostar e soltar
    std::vector<std::pair<int, PointF>> downs;
    std::vector<std::pair<int, PointF>> moves;
    int ups = 0;
    int cancels = 0;
};

struct FakeHost;

Spot atRight() {
    return {Side::Right, Align::Start, 0, "DP-1"};
}

// Saída virtual simulada. A resposta da pessoa ao portal é decidida pelo teste.
struct FakeScreen final : VirtualScreen {
    FakeScreen(FakeHost& owner, bool withTouch, Events events);
    ~FakeScreen() override;
    void start(const ScreenStream& s) override;
    void stop() override;
    void setVideo(Size, std::int32_t) override;
    void setBitrate(std::uint32_t) override {}
    void requestKeyframe() override;
    double encodeLoad() const override { return 0.2; }
    TouchInjector* touch() override { return injector ? &*injector : nullptr; }
    void arrange(const Placement& p) override;
    std::optional<Placement> placement() override;

    FakeHost& owner;
    Events events;
    std::optional<FakeInjector> injector;
};

struct FakeCamera final : CameraOutput {
    explicit FakeCamera(FakeHost& o) : owner(o) {}
    ~FakeCamera() override;
    void setOpen(bool open) override;
    void setRotation(Rotation r) override;
    void push(BytesView data) override;
    bool inUse() const override { return true; }
    FakeHost& owner;
};

struct FakeAudio final : AudioDevice {
    FakeAudio(int& count, std::atomic<bool>& used) : alive(count), active(used) { ++alive; }
    ~FakeAudio() override {
        --alive;
        active = false;
    }
    void setActive(bool on) override { active = on; }
    int& alive;
    std::atomic<bool>& active;
};

struct FakeHost final : HostPlatform, Observed {
    HostAbilities abilities() override {
        mediaLost = false;
        HostAbilities all;
        all.available.fill(!mediaDown);
        all.speakers = {"MultiDisplay Speakers", "multidisplay.speakers"};
        all.microphone = {"MultiDisplay Microphone", "multidisplay.microphone"};
        all.camera = {"MultiDisplay Camera", "multidisplay.camera"};
        all.screen = "multidisplay:1";
        all.encoder = "teste";
        return all;
    }
    bool intact() override { return !mediaLost; }
    std::unique_ptr<VirtualScreen> openScreen(bool withTouch, VirtualScreen::Events e) override {
        auto created = std::make_unique<FakeScreen>(*this, withTouch, std::move(e));
        change([&] {
            screen = created.get();
            ++screensCreated;
        });
        if (portalSilent) return created;
        if (portal == Reason::None) {
            created->events.opened();
        } else {
            created->events.closed(portal);
        }
        return created;
    }
    std::unique_ptr<AudioDevice>
    openSpeakers(std::function<void(std::span<const float>)> f) override {
        speakers = std::move(f);
        change([&] { ++speakersCreated; });
        return std::make_unique<FakeAudio>(audioAlive, speakersActive);
    }
    std::unique_ptr<AudioDevice> openMicrophone(std::function<void(std::span<float>)> f) override {
        microphone = std::move(f);
        return std::make_unique<FakeAudio>(audioAlive, microphoneActive);
    }
    std::unique_ptr<CameraOutput> openCamera(CameraOutput::Events e) override {
        cameraEvents = std::move(e);
        return std::make_unique<FakeCamera>(*this);
    }

    std::atomic<bool> mediaLost{false}; // o serviço de mídia reiniciou desde a última consulta
    std::atomic<bool> mediaDown{false}; // e ainda não voltou
    Reason portal = Reason::None;
    bool portalSilent = false; // a pessoa ainda não respondeu à janela do sistema
    bool allowsTouch = true;
    Micros touchSpacing{0};
    FakeScreen* screen = nullptr;
    int screensCreated = 0;
    int screensAlive = 0;
    int keyframes = 0;
    std::vector<ScreenStream> streams;
    bool capturing = false;
    std::optional<Placement> arranged;
    int arrangements = 0;
    int arrangedAtStart = 0;                 // pedidos de lugar já feitos quando a captura começou
    bool obeys = true;                       // aceita os pedidos de posição
    std::atomic<Millis> slowness{Millis{0}}; // quanto demora uma mudança de qualidade
    std::function<void(std::span<const float>)> speakers;
    std::function<void(std::span<float>)> microphone;
    int audioAlive = 0;
    std::atomic<bool> speakersActive{false}; // o aparelho está usando o dispositivo
    std::atomic<bool> microphoneActive{false};
    int speakersCreated = 0;
    CameraOutput::Events cameraEvents;
    int cameraOpenings = 0;
    bool cameraOpen = false;
    bool cameraAlive = true;
    std::optional<Rotation> cameraRotation;
    std::vector<Bytes> cameraFrames;
};

FakeScreen::FakeScreen(FakeHost& o, bool withTouch, Events e) : owner(o), events(std::move(e)) {
    owner.change([&] { ++owner.screensAlive; });
    if (withTouch && owner.allowsTouch) injector.emplace(owner, owner.touchSpacing);
}
FakeScreen::~FakeScreen() {
    owner.change([&] {
        --owner.screensAlive;
        owner.screen = nullptr;
    });
}
void FakeScreen::start(const ScreenStream& s) {
    owner.change([&] {
        owner.streams.push_back(s);
        owner.arrangedAtStart = owner.arrangements;
        owner.capturing = true;
    });
}
void FakeScreen::stop() {
    owner.change([&] { owner.capturing = false; });
}
void FakeScreen::setVideo(Size, std::int32_t) {
    std::this_thread::sleep_for(owner.slowness.load());
}
void FakeScreen::requestKeyframe() {
    owner.change([&] { ++owner.keyframes; });
}
void FakeScreen::arrange(const Placement& p) {
    Arrangement result{"Virtual-1", p, std::nullopt};
    owner.change([&] {
        ++owner.arrangements;
        if (!owner.obeys) return;
        // Sem um lugar pedido, os ambientes põem a saída nova à direita.
        owner.arranged = Placement{p.scale, p.spot.value_or(atRight())};
        result.settled = owner.arranged;
    });
    events.arranged(result);
}
std::optional<Placement> FakeScreen::placement() {
    return owner.arranged;
}
FakeCamera::~FakeCamera() {
    owner.change([&] { owner.cameraAlive = false; });
}
void FakeCamera::setOpen(bool open) {
    owner.change([&] {
        owner.cameraOpen = open;
        if (open) ++owner.cameraOpenings;
    });
}
void FakeCamera::setRotation(Rotation r) {
    owner.change([&] { owner.cameraRotation = r; });
}
void FakeCamera::push(BytesView data) {
    owner.change([&] { owner.cameraFrames.emplace_back(data.begin(), data.end()); });
}

// O que o PC mostra do aparelho dos testes, com o pareamento, que não é de nenhum em particular.
struct View : SessionSnapshot {
    PairingView pairing;
};

// O que cada programa guarda em disco e encontra ao abrir de novo.
struct Installation {
    std::string name;
    Identity identity = *Identity::create();
    std::string trusted = "[]";

    [[nodiscard]] Fingerprint id() const { return identity.fingerprint(); }
};

// Um PC, um aparelho e a rede local entre eles.
class HostTest : public testing::Test {
  protected:
    HostTest() {
        settings.displayName = "PC";
        startHost();
        device = makeDevice(phone, tablet);
    }
    ~HostTest() override {
        device.reset();
        listener.reset();
        host.reset();
    }

    void startHost() {
        host = std::make_unique<HostEngine>(HostEngine::Config{
            computer.identity, computer.trusted, keep(computer), settings,
            [this](std::int32_t number) {
                // Vive tanto quanto o teste, e não quanto a sessão.
                return std::shared_ptr<HostPlatform>(std::shared_ptr<void>(),
                                                     number == 1 ? &pc : &others[number]);
            },
            [this](const HostSettings& s) { seen.change([&] { saved = s; }); },
            [this](const HostSnapshot& s) { seen.change([&] { show(s); }); },
            [this](std::int32_t number) { seen.change([&] { erased.push_back(number); }); }});
        listen({"127.0.0.1", 0});
    }
    void show(const HostSnapshot& s) {
        all = s;
        const auto mine =
            std::ranges::find(s.sessions, toHex(tablet.id()), &SessionSnapshot::deviceId);
        static_cast<SessionSnapshot&>(snapshot) =
            mine != s.sessions.end() ? *mine : SessionSnapshot{};
        snapshot.pairing = s.pairing;
        // Quem não chegou a virar sessão explica por quê no lugar de onde veio.
        for (const auto& [origin, reason] : s.failures) snapshot.reason = reason;
        phases.push_back(snapshot.phase);
    }
    [[nodiscard]] std::shared_ptr<HostSession> session() const {
        return host->session(tablet.id());
    }
    void listen(const Endpoint& address) {
        listener = TcpListener::open(
            address, {}, [this](std::unique_ptr<ByteChannel> channel, const auto& peer) {
                seen.change([&] { lan = std::move(channel); });
                host->accept(
                    {std::make_unique<SharedChannel>(lan), RouteKind::Lan, "127.0.0.1", peer});
            });
    }
    // A rede some sem despedida e as novas conexões falham até listen().
    Endpoint loseNetwork() {
        const Endpoint address = listener->endpoint();
        listener.reset();
        lan->close();
        return address;
    }
    static std::function<bool(const std::string&)> keep(Installation& owner) {
        return [&owner](const std::string& json) {
            owner.trusted = json;
            return true;
        };
    }
    static std::unique_ptr<DeviceEngine> makeDevice(FakePlatform& platform, Installation& owner) {
        auto engine = std::make_unique<DeviceEngine>(
            DeviceEngine::Config{owner.identity, owner.name, owner.trusted, keep(owner)}, platform);
        msg::DeviceCapabilities capabilities;
        capabilities.panel = {2560, 1600};
        capabilities.densityDpi = 320;
        capabilities.decoder = {{4096, 2176}, 60, true};
        capabilities.encoder = {{1920, 1080}, 30, true};
        capabilities.frontCamera = true;
        capabilities.microphone = true;
        engine->setCapabilities(capabilities);
        engine->setView({2560, 1600});
        return engine;
    }

    // Fecha os dois programas e os abre com o que cada um gravou.
    void restartBoth() {
        device.reset();
        listener.reset();
        host.reset();
        seen.change([&] { show({}); });
        phone.change([&] { phone.snapshot = {}; });
        startHost();
        device = makeDevice(phone, tablet);
    }

    template <class F>
    bool hostSees(F&& ready) {
        return seen.wait(std::forward<F>(ready));
    }
    // Para uso dentro de hostSees(); fora dele, now() devolve uma cópia tirada sob a trava.
    [[nodiscard]] FeatureState state(Feature f) const { return snapshot.features[index(f)].state; }
    [[nodiscard]] View now() {
        return seen.read([this] { return snapshot; });
    }
    [[nodiscard]] int screensCreated() {
        return pc.read([this] { return pc.screensCreated; });
    }
    [[nodiscard]] bool wanted(Feature f) { return now().features[index(f)].wanted; }
    // Tudo ligado nos dois lados: ninguém precisou responder a nenhuma pergunta.
    [[nodiscard]] bool everythingOn() {
        return hostSees([&] {
                   return std::ranges::all_of(
                       kAllFeatures, [&](Feature f) { return state(f) == FeatureState::On; });
               }) &&
               phone.wait([&] {
                   return phone.playing && phone.recording && phone.plan &&
                          phone.state(Feature::Touch) == FeatureState::On;
               }) &&
               pc.wait([&] { return pc.capturing && pc.cameraOpen; });
    }
    // Toque, microfone e câmera parados nos dois lados pelo bloqueio, e ainda marcados.
    [[nodiscard]] bool sensorsHeld() {
        const auto held = [](const std::array<FeatureStatus, kFeatureCount>& features) {
            return std::ranges::all_of(kAllFeatures, [&](Feature f) {
                const FeatureStatus& status = features[index(f)];
                return !isSensitive(f) || (status.state == FeatureState::Off && status.wanted &&
                                           status.reason == Reason::Locked);
            });
        };
        return hostSees([&] { return held(snapshot.features); }) && phone.wait([&] {
            return held(phone.snapshot.features) && !phone.recording && !phone.plan;
        });
    }
    void closeScreenFromDesktop(Reason reason = Reason::Revoked) {
        const auto closed = pc.read([this] { return pc.screen->events.closed; });
        closed(reason);
    }

    // Lê o QR Code e para na pergunta feita à pessoa que está no PC.
    void askToPair() {
        host->openPairing(listener->endpoint());
        ASSERT_TRUE(hostSees([&] { return !snapshot.pairing.uri.empty(); }));
        const auto invite = Invite::parse(now().pairing.uri);
        ASSERT_TRUE(invite);
        device->connect(*invite);
        ASSERT_TRUE(hostSees([&] { return snapshot.pairing.asking; }));
    }
    // Pareia pelo QR Code, com confirmação no PC, e espera a imagem começar.
    void pair() {
        ASSERT_NO_FATAL_FAILURE(askToPair());
        host->answerPairing(true);
        ASSERT_TRUE(hostSees([&] { return snapshot.phase == HostPhase::Connected; }));
        if (pc.portal != Reason::None) return;
        ASSERT_TRUE(pc.wait([&] { return pc.capturing; }));
    }
    // Liga microfone e câmera a pedido do PC, com aprovação no aparelho.
    void shareSensors() {
        for (const Feature f : {Feature::Microphone, Feature::Camera}) {
            session()->setFeature(f, true);
            ASSERT_TRUE(phone.wait([&] {
                return std::ranges::find(phone.snapshot.approvals, f) !=
                       phone.snapshot.approvals.end();
            }));
            device->answerApproval(f, true);
        }
        ASSERT_TRUE(phone.wait([&] { return phone.recording && phone.plan; }));
        ASSERT_TRUE(pc.wait([&] { return pc.cameraOpen; }));
        // O estado chega à janela por outra thread, depois de o aparelho já ter reagido.
        ASSERT_TRUE(hostSees([&] {
            return state(Feature::Microphone) == FeatureState::On &&
                   state(Feature::Camera) == FeatureState::On;
        }));
    }
    void enableTouch() {
        session()->setFeature(Feature::Touch, true);
        ASSERT_TRUE(phone.wait([&] { return phone.state(Feature::Touch) == FeatureState::On; }));
        ASSERT_TRUE(hostSees([&] { return state(Feature::Touch) == FeatureState::On; }));
    }
    // Derruba a conexão sem despedida, como um cabo arrancado.
    void cutLink() {
        ASSERT_TRUE(relay);
        relay->cut();
    }

    // Intermediário que permite cortar o cabo no meio da sessão, ou só segurar o que passa por ele.
    class Relay {
      public:
        Relay(std::shared_ptr<ByteChannel> host, std::shared_ptr<ByteChannel> device)
            : host_(std::move(host)), device_(std::move(device)),
              forward_([this] { pump(*host_, *device_, holdsToDevice_); }),
              backward_([this] { pump(*device_, *host_, holdsToHost_); }) {}
        ~Relay() {
            cut();
            forward_.join();
            backward_.join();
        }
        void cut() {
            host_->close();
            device_->close();
            hold(false, false);
        }
        void hold(bool toDevice, bool toHost) {
            holdsToDevice_ = toDevice;
            holdsToHost_ = toHost;
            holdsToDevice_.notify_all();
            holdsToHost_.notify_all();
        }

      private:
        static void pump(ByteChannel& from, ByteChannel& to, const std::atomic<bool>& held) {
            std::array<std::uint8_t, 16384> buffer{};
            while (const std::size_t size = from.read(buffer)) {
                held.wait(true);
                if (!to.write(BytesView(buffer).first(size))) break;
            }
            to.close();
        }
        std::shared_ptr<ByteChannel> host_;
        std::shared_ptr<ByteChannel> device_;
        std::atomic<bool> holdsToDevice_{false};
        std::atomic<bool> holdsToHost_{false};
        std::thread forward_;
        std::thread backward_;
    };
    void plugCable() {
        auto [hostEnd, hostSide] = channelPair();
        auto [deviceEnd, deviceSide] = channelPair();
        relay = std::make_unique<Relay>(std::move(hostSide), std::move(deviceSide));
        host->accept({.channel = std::make_unique<CountedChannel>(std::move(hostEnd), cables),
                      .route = RouteKind::Usb,
                      .origin = "1-1"});
        device->connect(std::make_unique<CountedChannel>(std::move(deviceEnd), cables), false);
    }
    // Tudo ligado e pelo cabo.
    void shareEverythingByCable() {
        pair();
        plugCable();
        ASSERT_TRUE(hostSees([&] {
            return snapshot.phase == HostPhase::Connected && snapshot.route == RouteKind::Usb;
        }));
        session()->setFeature(Feature::Playback, true);
        enableTouch();
        shareSensors();
        ASSERT_TRUE(everythingOn());
    }

    // Mais um aparelho, com o sistema e a instalação dele.
    struct Extra {
        explicit Extra(std::string name) : tablet{std::move(name)} {
            device = makeDevice(phone, tablet);
        }
        FakePlatform phone;
        Installation tablet;
        std::unique_ptr<DeviceEngine> device;
    };
    [[nodiscard]] std::shared_ptr<HostSession> session(const Extra& other) const {
        return host->session(other.tablet.id());
    }
    // Para uso dentro de hostSees().
    [[nodiscard]] SessionSnapshot of(const Extra& other) const {
        const auto found =
            std::ranges::find(all.sessions, toHex(other.tablet.id()), &SessionSnapshot::deviceId);
        return found != all.sessions.end() ? *found : SessionSnapshot{};
    }
    [[nodiscard]] Reason failure(const std::string& origin) {
        return seen.read([&] {
            const auto found = all.failures.find(origin);
            return found != all.failures.end() ? found->second : Reason::None;
        });
    }
    // Pareia mais um pelo QR Code, até a pergunta ser respondida.
    void pairAlso(Extra& other) {
        host->openPairing(listener->endpoint());
        ASSERT_TRUE(hostSees([&] { return !snapshot.pairing.uri.empty(); }));
        other.device->connect(*Invite::parse(now().pairing.uri));
        ASSERT_TRUE(hostSees(
            [&] { return snapshot.pairing.asking && snapshot.pairing.name == other.tablet.name; }));
        host->answerPairing(true);
        ASSERT_TRUE(hostSees([&] { return !snapshot.pairing.asking; }));
    }
    void connectAlso(Extra& other) {
        ASSERT_NO_FATAL_FAILURE(pairAlso(other));
        ASSERT_TRUE(hostSees([&] { return of(other).phase == HostPhase::Connected; }));
        // O PC termina antes. Até o aparelho terminar, uma queda ainda é, para ele, uma conexão que
        // não deu certo, e ele não insiste.
        ASSERT_TRUE(
            other.phone.wait([&] { return other.phone.snapshot.phase == DevicePhase::Connected; }));
    }
    // Um cabo próprio, em outra porta.
    void plugAlso(Extra& other, const std::string& port, bool invited) {
        auto [hostEnd, deviceEnd] = channelPair();
        other.device->connect(std::move(deviceEnd), true);
        host->accept({.channel = std::move(hostEnd),
                      .route = RouteKind::Usb,
                      .origin = port,
                      .invited = invited});
    }

    FakeHost pc;
    FakePlatform phone;
    Observed seen;
    std::map<std::int32_t, FakeHost> others; // o PC visto pelas sessões seguintes
    HostSnapshot all;
    View snapshot;
    std::vector<HostPhase> phases;
    std::vector<std::int32_t> erased;
    HostSettings settings;
    HostSettings saved;
    Installation computer{"PC"};
    Installation tablet{"Tablet"};
    std::unique_ptr<Relay> relay;
    std::shared_ptr<std::atomic<int>> cables =
        std::make_shared<std::atomic<int>>(0); // pontas em uso
    std::shared_ptr<ByteChannel> lan;
    std::unique_ptr<HostEngine> host;
    std::unique_ptr<TcpListener> listener;
    std::unique_ptr<DeviceEngine> device;
};

std::vector<float> tone(std::size_t frames, int channels, double frequency) {
    std::vector<float> samples;
    for (std::size_t i = 0; i < frames; ++i) {
        const auto value = 0.5F * static_cast<float>(std::sin(2 * std::numbers::pi * frequency *
                                                              static_cast<double>(i) / 48'000.0));
        samples.insert(samples.end(), static_cast<std::size_t>(channels), value);
    }
    return samples;
}

float peakOf(std::span<const float> samples) {
    float peak = 0.0F;
    for (const float s : samples) peak = std::max(peak, std::abs(s));
    return peak;
}

} // namespace

TEST_F(HostTest, PareiaPorQrEAbreUmaTelaSo) {
    pair();
    EXPECT_EQ(screensCreated(), 1);
    EXPECT_EQ(pc.streams.at(0).display, (Size{1920, 1200}));
    EXPECT_EQ(now().deviceName, "Tablet");
    EXPECT_FALSE(now().pairing.open);
    // Densidade 320 em 2560×1600 vira 150% na tela de 1920×1200.
    ASSERT_TRUE(pc.wait([&] { return pc.arranged.has_value(); }));
    EXPECT_EQ(pc.arranged, (Placement{1.5, atRight()}));
    // O QR Code não liga sensores nem controle remoto.
    ASSERT_TRUE(hostSees([&] { return state(Feature::Camera) == FeatureState::Off; }));
    EXPECT_EQ(now().features[index(Feature::Touch)].state, FeatureState::Off);
    EXPECT_EQ(now().features[index(Feature::Microphone)].state, FeatureState::Off);

    pc.screen->events.frame(keyframeBytes(), Micros{1'000}, true);
    ASSERT_TRUE(phone.wait([&] { return phone.frames.size() == 1; }));
    EXPECT_TRUE(phone.frames[0].keyframe);
    ASSERT_TRUE(hostSees([&] { return snapshot.screen.display.valid(); }));
    const auto json = nlohmann::json::parse(seen.read([&] { return toJson(all, Micros{0}); }));
    ASSERT_EQ(json["sessions"].size(), 1U);
    EXPECT_EQ(json["sessions"][0]["phase"], "connected");
    EXPECT_EQ(json["sessions"][0]["screen"]["width"], 1920);
}

TEST_F(HostTest, AparelhoQueAindaNaoMediuATelaConectaEDepoisAAjusta) {
    device->setCapabilities({});
    pair();
    EXPECT_TRUE(hostSees([&] { return snapshot.screen.display == Size{1920, 1080}; }));
    device->setPanel({1600, 2560}, 320);
    EXPECT_TRUE(hostSees([&] { return snapshot.screen.display.portrait(); }));
}

TEST_F(HostTest, EscolhasGuardadasAparecemNosDoisLadosAoConectar) {
    pair();
    session()->setProfile(QualityProfile::Reading);
    ASSERT_TRUE(phone.wait([&] { return phone.snapshot.profile == QualityProfile::Reading; }));
    device->disconnect();
    ASSERT_TRUE(phone.wait([&] { return phone.snapshot.phase == DevicePhase::Idle; }));
    // Um aplicativo recém-aberto não sabe o que este PC guardou, nem o PC o que ele prefere.
    device->setProfile(QualityProfile::Automatic);
    device->setCameraPreference({true, 1080});
    device->connect(listener->endpoint(), false);
    EXPECT_TRUE(phone.wait([&] {
        return phone.snapshot.phase == DevicePhase::Connected &&
               phone.snapshot.profile == QualityProfile::Reading;
    }));
    EXPECT_EQ(now().preferences.profile, QualityProfile::Reading);
    device->setFeature(Feature::Camera, true);
    EXPECT_TRUE(hostSees([&] { return snapshot.cameraMaxHeight == 1080; }));
}

TEST_F(HostTest, NomeLongoDoAparelhoNaoImpedeAConexao) {
    std::string name;
    while (name.size() < 80) name += "ж";
    device.reset();
    tablet.name = name;
    device = makeDevice(phone, tablet);
    pair();
    EXPECT_FALSE(now().deviceName.empty());
    EXPECT_TRUE(name.starts_with(now().deviceName));
}

TEST_F(HostTest, ToqueSoPassaDepoisDeLigadoEChegaNoPontoCerto) {
    pair();
    device->touch({{1, TouchPhase::Down, {640, 800}}});
    device->cancelTouch();
    enableTouch();
    device->touch({{2, TouchPhase::Down, {640, 800}}, {3, TouchPhase::Down, {1920, 400}}});
    ASSERT_TRUE(pc.wait([&] { return pc.screen->injector->downs.size() == 2; }));
    const auto& downs = pc.screen->injector->downs;
    EXPECT_NEAR(downs[0].second.x, 0.25, 0.001);
    EXPECT_NEAR(downs[0].second.y, 0.50, 0.001);
    EXPECT_NEAR(downs[1].second.x, 0.75, 0.001);
    // Desligar no PC solta os contatos na hora.
    session()->setFeature(Feature::Touch, false);
    ASSERT_TRUE(pc.wait([&] { return pc.screen->injector->cancels == 2; }));
}

TEST_F(HostTest, ToquesRapidosEsperamOAmbienteFicarPronto) {
    pc.touchSpacing = Millis{20};
    pair();
    enableTouch();
    for (int i = 0; i < 3; ++i) {
        device->touch({{1, TouchPhase::Down, {640, 800}}});
        device->touch({{1, TouchPhase::Up, {640, 800}}});
    }
    ASSERT_TRUE(pc.wait([&] { return pc.screen->injector->ups == 3; }));
    const std::vector<Micros>& taps = pc.screen->injector->taps;
    ASSERT_EQ(taps.size(), 6U);
    for (std::size_t i = 1; i < taps.size(); ++i) {
        EXPECT_GE(taps[i] - taps[i - 1], pc.touchSpacing) << i;
    }
}

TEST_F(HostTest, TelaCompartilhadaSemInteracaoDeixaOToqueNegado) {
    // No GNOME, a permissão de interação é uma chave separada na mesma janela.
    pc.allowsTouch = false;
    pair();
    EXPECT_FALSE(now().touchGranted);
    session()->setFeature(Feature::Touch, true);
    ASSERT_TRUE(hostSees([&] {
        return snapshot.features[index(Feature::Touch)].reason == Reason::PermissionDenied;
    }));
    EXPECT_NE(now().features[index(Feature::Touch)].state, FeatureState::On);
    ASSERT_TRUE(pc.wait([&] { return pc.capturing; }));
    // Uma nova tentativa pergunta de novo, e agora a pessoa permite.
    pc.allowsTouch = true;
    enableTouch();
}

TEST_F(HostTest, PedidoDeToqueDoAparelhoDependeDoPc) {
    pair();
    device->setFeature(Feature::Touch, true);
    ASSERT_TRUE(hostSees([&] { return !snapshot.approvals.empty(); }));
    EXPECT_NE(now().features[index(Feature::Touch)].state, FeatureState::On);
    session()->answerApproval(Feature::Touch, false);
    ASSERT_TRUE(phone.wait([&] {
        return phone.snapshot.features[index(Feature::Touch)].reason == Reason::PermissionDenied;
    }));
}

TEST_F(HostTest, PedidoDeToqueRetiradoSomeDoPc) {
    pair();
    device->setFeature(Feature::Touch, true);
    ASSERT_TRUE(hostSees([&] { return !snapshot.approvals.empty(); }));
    device->setFeature(Feature::Touch, false);
    EXPECT_TRUE(hostSees([&] { return snapshot.approvals.empty(); }));
}

TEST_F(HostTest, SomVozECameraNosDoisSentidos) {
    pair();
    EXPECT_FALSE(pc.speakersActive || pc.microphoneActive);
    session()->setFeature(Feature::Playback, true);
    ASSERT_TRUE(phone.wait([&] { return phone.playing; }));
    shareSensors();
    EXPECT_TRUE(pc.speakersActive && pc.microphoneActive);

    const std::vector<float> stereo = tone(480, 2, 500);
    const std::vector<float> mono = tone(480, 1, 700);
    std::vector<float> heard(960);
    std::vector<float> voice(480);
    float heardPeak = 0.0F;
    float voicePeak = 0.0F;
    for (int i = 0; i < 300 && (heardPeak < 0.3F || voicePeak < 0.3F); ++i) {
        pc.speakers(stereo);
        device->microphone().push(mono);
        std::this_thread::sleep_for(Millis{10});
        device->playback().pull(heard, SteadyClock::instance().now());
        pc.microphone(voice);
        heardPeak = std::max(heardPeak, peakOf(heard));
        voicePeak = std::max(voicePeak, peakOf(voice));
    }
    EXPECT_GT(heardPeak, 0.3F);
    EXPECT_GT(voicePeak, 0.3F);
    EXPECT_GT(session()->microphoneLevel(), 0.2F);

    // O primeiro quadro pode ter chegado antes de o decodificador abrir: o PC pede outro inteiro.
    ASSERT_TRUE(phone.wait([&] { return phone.cameraKeyframes == 1; }));
    device->setCameraRotation(90);
    ASSERT_TRUE(pc.wait([&] { return pc.cameraRotation == Rotation::Quarter; }));
    const std::uint32_t epoch = phone.read([&] { return phone.plan->epoch; });
    ASSERT_TRUE(device->sendCameraFrame(epoch, keyframeBytes(), Micros{5}, true));
    ASSERT_TRUE(pc.wait([&] { return pc.cameraFrames.size() == 1; }));

    // Silenciar no aparelho corta a voz na origem e no PC.
    device->setFeature(Feature::Microphone, false);
    ASSERT_TRUE(hostSees([&] { return state(Feature::Microphone) == FeatureState::Off; }));
    pc.microphone(voice);
    EXPECT_EQ(peakOf(voice), 0.0F);
    EXPECT_FALSE(pc.microphoneActive);
    // As outras funções seguem ligadas.
    EXPECT_EQ(now().features[index(Feature::Playback)].state, FeatureState::On);
    EXPECT_EQ(now().features[index(Feature::Camera)].state, FeatureState::On);
    device->setFeature(Feature::Camera, false);
    ASSERT_TRUE(pc.wait([&] { return !pc.cameraOpen; }));
}

TEST_F(HostTest, CameraQueQuebraTentaDeNovoEDepoisSeDesligaDizendoPorQue) {
    ASSERT_NO_FATAL_FAILURE(pair());
    ASSERT_NO_FATAL_FAILURE(shareSensors());
    ASSERT_TRUE(phone.wait([&] { return phone.cameraKeyframes == 1; }));
    pc.cameraEvents.failed();
    ASSERT_TRUE(phone.wait([&] { return phone.cameraKeyframes == 2; }));
    EXPECT_EQ(pc.read([&] { return pc.cameraOpenings; }), 2);
    EXPECT_EQ(now().features[index(Feature::Camera)].state, FeatureState::On);

    pc.cameraEvents.failed();
    ASSERT_TRUE(phone.wait([&] { return !phone.plan; }));
    EXPECT_FALSE(pc.read([&] { return pc.cameraOpen; }));
    ASSERT_TRUE(hostSees([&] { return state(Feature::Camera) == FeatureState::Off; }));
    EXPECT_EQ(now().features[index(Feature::Camera)].reason, Reason::Internal);
}

TEST_F(HostTest, MedidorDeVozFuncionaSemProgramaGravando) {
    pair();
    shareSensors();
    const std::vector<float> mono = tone(480, 1, 700);
    for (int i = 0; i < 200 && session()->microphoneLevel() < 0.3F; ++i) {
        device->microphone().push(mono);
        std::this_thread::sleep_for(Millis{10});
    }
    EXPECT_GT(session()->microphoneLevel(), 0.3F);
}

TEST_F(HostTest, FecharOAgenteAvisaOAparelho) {
    pair();
    host.reset();
    ASSERT_TRUE(phone.wait([&] { return phone.snapshot.phase == DevicePhase::Idle; }));
    EXPECT_EQ(phone.now().reason, Reason::UserRequest);
}

TEST_F(HostTest, CalorReduzAImagemSoDoAparelhoQueEstaQuente) {
    // Quente desde antes de conectar: não haverá mudança para o sistema anunciar.
    device->setThermal(4);
    pair();
    ASSERT_TRUE(hostSees(
        [&] { return snapshot.quality.level > 0 && snapshot.quality.cause == Reason::Thermal; }));
    // Outro aparelho, no lugar que o primeiro deixa ao ser esquecido.
    host->forget(tablet.id());
    ASSERT_TRUE(hostSees([&] { return erased.size() == 1; }));
    device.reset();
    seen.change([&] { tablet = Installation{"Tablet"}; });
    device = makeDevice(phone, tablet);
    pair();
    pc.read([&] { EXPECT_EQ(pc.streams.back().video, pc.streams.back().display); });
}

TEST_F(HostTest, EstranhosMudosSaoLimitadosENaoImpedemOPareamento) {
    constexpr std::size_t kSlots = 8;
    std::vector<std::unique_ptr<SocketChannel>> strangers;
    for (std::size_t i = 0; i < kSlots * 2; ++i) {
        strangers.push_back(SocketChannel::connect(listener->endpoint(), Micros{5'000'000}));
        ASSERT_TRUE(strangers.back());
    }
    // O excedente é desligado na hora; os demais ainda têm o prazo da apresentação.
    const auto refused = std::ranges::count_if(strangers, [](const auto& stranger) {
        std::array<std::uint8_t, 16> buffer{};
        stranger->setReadDeadline(SteadyClock::instance().now() + Micros{100'000});
        return stranger->read(buffer) == 0 && stranger->closed();
    });
    EXPECT_EQ(refused, static_cast<std::ptrdiff_t>(kSlots));

    std::size_t before = 0;
    ASSERT_TRUE(hostSees([&] {
        before = phases.size();
        return true;
    }));
    strangers.clear();
    ASSERT_TRUE(hostSees([&] { return phases.size() >= before + kSlots; }));
    EXPECT_EQ(now().reason, Reason::None);
    pair();
}

TEST_F(HostTest, JanelaDePareamentoFechaQuandoUmConhecidoConecta) {
    pair();
    device->disconnect();
    ASSERT_TRUE(hostSees([&] { return snapshot.phase == HostPhase::Idle; }));
    host->openPairing(listener->endpoint());
    ASSERT_TRUE(hostSees([&] { return !snapshot.pairing.uri.empty(); }));
    const auto invite = Invite::parse(now().pairing.uri);
    device->connect(listener->endpoint(), false);
    ASSERT_TRUE(hostSees([&] { return snapshot.phase == HostPhase::Connected; }));
    session()->end(Reason::UserRequest);
    ASSERT_TRUE(hostSees([&] { return snapshot.phase == HostPhase::Idle; }));

    FakePlatform otherPlatform;
    Installation otherTablet{"Outro"};
    auto other = makeDevice(otherPlatform, otherTablet);
    other->connect(*invite);
    EXPECT_TRUE(
        otherPlatform.wait([&] { return otherPlatform.snapshot.reason == Reason::NotPaired; }));
    EXPECT_FALSE(now().pairing.asking);
}

// Enquanto o canal anterior existir, o cabo parece ocupado e um pedido de conexão é ignorado.
TEST_F(HostTest, CaboFicaLivreNasDuasPontasQuandoASessaoTermina) {
    pair();
    plugCable();
    ASSERT_TRUE(hostSees([&] {
        return snapshot.phase == HostPhase::Connected && snapshot.route == RouteKind::Usb;
    }));
    EXPECT_EQ(*cables, 2);
    session()->end(Reason::UserRequest);
    ASSERT_TRUE(hostSees([&] { return snapshot.phase == HostPhase::Idle; }));
    ASSERT_TRUE(phone.wait([&] { return phone.snapshot.phase == DevicePhase::Idle; }));
    EXPECT_EQ(*cables, 0);
}

TEST_F(HostTest, CaboArrancadoReservaATelaEVoltaComoEstava) {
    ASSERT_NO_FATAL_FAILURE(shareEverythingByCable());
    // Trocar de rota não recria a tela nem os dispositivos.
    pc.read([&] { EXPECT_EQ(pc.streams.size(), 2U); });
    EXPECT_EQ(screensCreated(), 1);

    cutLink();
    ASSERT_TRUE(hostSees([&] { return snapshot.phase == HostPhase::Waiting; }));
    pc.read([&] {
        EXPECT_FALSE(pc.capturing);
        EXPECT_FALSE(pc.cameraOpen);
        EXPECT_EQ(pc.screensAlive, 1);
    });
    ASSERT_TRUE(phone.wait([&] { return phone.snapshot.phase == DevicePhase::Idle; }));
    EXPECT_FALSE(phone.sensing());

    plugCable();
    ASSERT_TRUE(pc.wait([&] { return pc.streams.size() == 3 && pc.capturing; }));
    EXPECT_EQ(screensCreated(), 1);
    EXPECT_TRUE(everythingOn());
}

// O enlace falha por um instante e volta antes de a sessão acabar. Cada lado pode notar sozinho.
TEST_F(HostTest, FalhaCurtaPausaOsSensoresEDevolveTudo) {
    ASSERT_NO_FATAL_FAILURE(shareEverythingByCable());
    for (const auto& [toDevice, toHost] :
         {std::pair{true, true}, std::pair{true, false}, std::pair{false, true}}) {
        relay->hold(toDevice, toHost);
        if (toHost) {
            ASSERT_TRUE(hostSees([&] { return snapshot.phase == HostPhase::Suspended; }));
            EXPECT_TRUE(pc.wait([&] { return !pc.capturing && !pc.cameraOpen; }));
        }
        if (toDevice) {
            ASSERT_TRUE(phone.wait([&] { return phone.snapshot.phase == DevicePhase::Suspended; }));
            EXPECT_FALSE(phone.sensing());
        }
        relay->hold(false, false);
        EXPECT_TRUE(everythingOn()) << toDevice << toHost;
    }
    EXPECT_EQ(screensCreated(), 1);
}

TEST_F(HostTest, EscolhasSobrevivemAoReinicioDosDoisProgramas) {
    pair();
    // Cada uma marcada por um lado: a escolha é a mesma.
    device->setFeature(Feature::Playback, true);
    enableTouch();
    shareSensors();
    ASSERT_TRUE(everythingOn());
    restartBoth();
    device->connect(listener->endpoint(), false);
    ASSERT_TRUE(everythingOn());

    // E o que alguém desmarca, de qualquer lado, também continua como ficou.
    device->setFeature(Feature::Playback, false);
    device->setFeature(Feature::Touch, false);
    session()->setFeature(Feature::Camera, false);
    session()->setFeature(Feature::Microphone, false);
    const auto allOff = [&] {
        return std::ranges::count(phone.snapshot.features, FeatureState::Off,
                                  &FeatureStatus::state) == 4;
    };
    ASSERT_TRUE(phone.wait(allOff));
    ASSERT_TRUE(hostSees([&] { return state(Feature::Touch) == FeatureState::Off; }));
    restartBoth();
    device->connect(listener->endpoint(), false);
    ASSERT_TRUE(pc.wait([&] { return pc.capturing; }));
    std::this_thread::sleep_for(Millis{300});
    EXPECT_TRUE(phone.read(allOff));
    EXPECT_TRUE(now().approvals.empty());
}

TEST_F(HostTest, PermissaoDoToqueValeAteAPessoaPedirParaPerguntarDeNovo) {
    pair();
    const auto touchOn = [&] { return phone.state(Feature::Touch) == FeatureState::On; };
    const auto touchOff = [&] { return state(Feature::Touch) == FeatureState::Off; };
    device->setFeature(Feature::Touch, true);
    ASSERT_TRUE(hostSees([&] { return !snapshot.approvals.empty(); }));
    session()->answerApproval(Feature::Touch, true);
    ASSERT_TRUE(phone.wait(touchOn));
    // Desmarcar não é retirar a permissão.
    device->setFeature(Feature::Touch, false);
    ASSERT_TRUE(hostSees(touchOff));
    device->setFeature(Feature::Touch, true);
    ASSERT_TRUE(phone.wait(touchOn));

    restartBoth();
    device->connect(listener->endpoint(), false);
    ASSERT_TRUE(phone.wait(touchOn));
    host->askAgain(host->trustedDevices().at(0).id);
    ASSERT_TRUE(phone.wait([&] { return !touchOn(); }));
    EXPECT_TRUE(hostSees([&] { return !snapshot.features[index(Feature::Touch)].wanted; }));
    device->setFeature(Feature::Touch, true);
    EXPECT_TRUE(hostSees([&] { return !snapshot.approvals.empty(); }));
    EXPECT_FALSE(phone.read(touchOn));
}

TEST_F(HostTest, ToqueMarcadoVemComATela) {
    pair();
    enableTouch();
    const auto touchOn = [&] { return phone.state(Feature::Touch) == FeatureState::On; };
    for (const bool byDevice : {false, true}) {
        if (byDevice) {
            device->setFeature(Feature::Screen, false);
        } else {
            session()->setFeature(Feature::Screen, false);
        }
        ASSERT_TRUE(pc.wait([&] { return pc.screensAlive == 0; }));
        ASSERT_TRUE(phone.wait([&] { return !touchOn(); }));
        const auto marked = [&] { return snapshot.features[index(Feature::Touch)].wanted; };
        ASSERT_TRUE(
            hostSees([&] { return state(Feature::Touch) == FeatureState::Off && marked(); }));
        // Marcar o toque sem tela também espera por ela, em vez de abri-la.
        session()->setFeature(Feature::Touch, false);
        ASSERT_TRUE(hostSees([&] { return !marked(); }));
        session()->setFeature(Feature::Touch, true);
        ASSERT_TRUE(hostSees(marked));
        std::this_thread::sleep_for(Millis{100});
        EXPECT_EQ(screensCreated(), byDevice ? 2 : 1);
        device->setFeature(Feature::Screen, true);
        ASSERT_TRUE(phone.wait(touchOn));
        // Uma janela do sistema só: a tela já é pedida com o toque.
        EXPECT_EQ(screensCreated(), byDevice ? 3 : 2);
    }
}

TEST_F(HostTest, SemJanelaNoPcOsSensoresPausamEVoltamComEla) {
    ASSERT_NO_FATAL_FAILURE(shareEverythingByCable());
    host->setWatched(false);
    ASSERT_TRUE(phone.wait([&] {
        return !phone.recording && !phone.plan && phone.state(Feature::Touch) == FeatureState::Off;
    }));
    // Tela e som não vigiam ninguém e continuam.
    EXPECT_TRUE(phone.read([&] { return phone.playing; }));
    pc.read([&] { EXPECT_TRUE(pc.capturing); });
    for (const Feature f : kAllFeatures) EXPECT_TRUE(wanted(f));
    // Nem o aparelho os liga enquanto o PC não tiver onde mostrar.
    device->setFeature(Feature::Camera, true);
    ASSERT_TRUE(pc.wait([&] { return pc.cameraOpenings == 2; }));
    ASSERT_TRUE(phone.wait([&] { return !phone.plan; }));
    host->setWatched(true);
    EXPECT_TRUE(everythingOn());

    // O mesmo vale para quem se conecta com a janela fechada.
    host->setWatched(false);
    cutLink();
    ASSERT_TRUE(phone.wait([&] { return phone.snapshot.phase == DevicePhase::Idle; }));
    plugCable();
    ASSERT_TRUE(phone.wait([&] { return phone.playing; }));
    std::this_thread::sleep_for(Millis{300});
    pc.read([&] { EXPECT_FALSE(pc.cameraOpen); });
    EXPECT_NE(phone.now().features[index(Feature::Touch)].state, FeatureState::On);
    host->setWatched(true);
    EXPECT_TRUE(everythingOn());
}

TEST_F(HostTest, ServicoDeMidiaQueReiniciaRefazASessaoSozinho) {
    pair();
    shareSensors();
    session()->setFeature(Feature::Playback, true);
    ASSERT_TRUE(phone.wait([&] { return phone.state(Feature::Playback) == FeatureState::On; }));
    pc.mediaLost = true;
    // Tela e dispositivos antigos já não existem no sistema; os novos nascem com a sessão nova.
    EXPECT_TRUE(pc.wait([&] { return pc.screensCreated == 2 && pc.speakersCreated == 2; }));
    EXPECT_TRUE(hostSees([&] {
        return snapshot.phase == HostPhase::Connected &&
               state(Feature::Playback) == FeatureState::On;
    }));
    EXPECT_TRUE(pc.wait([&] { return pc.capturing && pc.screensAlive == 1; }));
    EXPECT_TRUE(phone.wait([&] { return phone.recording && phone.plan; }));
}

// O KDE encerra a tela por conta própria quando perde o PipeWire, antes de a queda ser notada aqui.
TEST_F(HostTest, TelaLevadaPelaQuedaDoServicoDeMidiaVoltaComASessao) {
    pair();
    closeScreenFromDesktop();
    ASSERT_TRUE(hostSees([&] { return snapshot.screenPhase == ScreenPhase::Closed; }));
    pc.mediaLost = true;
    EXPECT_TRUE(pc.wait([&] { return pc.screensCreated == 2 && pc.capturing; }));
    EXPECT_TRUE(phone.wait([&] { return phone.state(Feature::Screen) == FeatureState::On; }));
}

TEST_F(HostTest, TelaEncerradaPorQuemUsaNaoVoltaComOServicoDeMidia) {
    pair();
    for (const bool byDesktop : {false, true}) {
        ASSERT_TRUE(pc.wait([&] { return pc.capturing; }));
        if (byDesktop) {
            closeScreenFromDesktop();
        } else {
            session()->setFeature(Feature::Screen, false);
        }
        ASSERT_TRUE(hostSees([&] { return snapshot.screenPhase == ScreenPhase::Closed; }));
        // Encerrada bem antes da queda, foi por escolha de alguém, e não por falta do serviço.
        if (byDesktop) std::this_thread::sleep_for(Millis{2200});
        const int screens = screensCreated();
        const int sessions = pc.read([this] { return pc.speakersCreated; });
        pc.mediaLost = true;
        ASSERT_TRUE(pc.wait([&] { return pc.speakersCreated == sessions + 1; }));
        ASSERT_TRUE(hostSees([&] { return snapshot.phase == HostPhase::Connected; }));
        std::this_thread::sleep_for(Millis{300});
        EXPECT_EQ(screensCreated(), screens) << byDesktop;
        session()->setFeature(Feature::Screen, true);
    }
}

TEST_F(HostTest, TelaESomVoltamMesmoSeOServicoDeMidiaDemorar) {
    // A tela aberta à mão também volta, e não só a que se abre a cada conexão.
    host->updateSettings([](HostSettings& s) { s.startScreen = false; });
    ASSERT_NO_FATAL_FAILURE(askToPair());
    host->answerPairing(true);
    ASSERT_TRUE(phone.wait([&] { return phone.state(Feature::Playback) == FeatureState::Off; }));
    session()->setFeature(Feature::Screen, true);
    session()->setFeature(Feature::Playback, true);
    ASSERT_TRUE(phone.wait([&] { return phone.state(Feature::Playback) == FeatureState::On; }));
    ASSERT_TRUE(pc.wait([&] { return pc.capturing; }));
    pc.mediaDown = true;
    pc.mediaLost = true;
    // O aparelho se reconecta antes de o serviço voltar e não encontra função nenhuma.
    ASSERT_TRUE(hostSees([&] {
        return snapshot.phase == HostPhase::Connected &&
               state(Feature::Playback) == FeatureState::Unavailable;
    }));
    pc.mediaDown = false;
    pc.mediaLost = true;
    EXPECT_TRUE(hostSees([&] { return state(Feature::Playback) == FeatureState::On; }));
    EXPECT_TRUE(pc.wait([&] { return pc.capturing && pc.screensAlive == 1; }));
}

TEST_F(HostTest, TelaAbreQuandoOServicoDeMidiaChegaDepoisDoAparelho) {
    pc.mediaDown = true;
    ASSERT_NO_FATAL_FAILURE(askToPair());
    host->answerPairing(true);
    ASSERT_TRUE(hostSees([&] { return snapshot.phase == HostPhase::Connected; }));
    EXPECT_EQ(screensCreated(), 0);
    pc.mediaDown = false;
    pc.mediaLost = true;
    EXPECT_TRUE(pc.wait([&] { return pc.capturing; }));
}

TEST_F(HostTest, ServicoDeMidiaQueReiniciaNaQuedaNaoDeixaDispositivosMortos) {
    pair();
    const Endpoint address = loseNetwork();
    ASSERT_TRUE(hostSees([&] { return snapshot.phase == HostPhase::Waiting; }));
    pc.mediaLost = true;
    listen(address);
    EXPECT_TRUE(pc.wait([&] { return pc.screensCreated == 2 && pc.speakersCreated == 2; }));
    EXPECT_TRUE(pc.wait([&] { return pc.capturing && pc.screensAlive == 1; }));
}

TEST_F(HostTest, SemRetornoATelaSaiEmCincoSegundos) {
    pair();
    plugCable();
    ASSERT_TRUE(hostSees([&] { return snapshot.route == RouteKind::Usb; }));
    ASSERT_TRUE(pc.wait([&] { return pc.streams.size() == 2; }));
    const Micros cut = SteadyClock::instance().now();
    cutLink();
    ASSERT_TRUE(pc.wait([&] { return pc.screensAlive == 0; }));
    const Micros elapsed = SteadyClock::instance().now() - cut;
    EXPECT_GT(elapsed, Micros{4'000'000});
    EXPECT_LT(elapsed, Micros{7'000'000});
    ASSERT_TRUE(hostSees([&] { return snapshot.phase == HostPhase::Idle; }));
    EXPECT_FALSE(pc.cameraAlive);
    EXPECT_EQ(pc.audioAlive, 0);
}

TEST_F(HostTest, RedeQueVoltaDepoisDoPrazoRetomaSozinhaComoEstava) {
    pair();
    shareSensors();
    const Endpoint address = loseNetwork();
    ASSERT_TRUE(hostSees([&] { return snapshot.phase == HostPhase::Waiting; }));
    ASSERT_TRUE(pc.wait([&] { return pc.screensAlive == 0; }));
    listen(address);
    ASSERT_TRUE(pc.wait([&] { return pc.screensAlive == 1 && pc.capturing; }));
    EXPECT_EQ(screensCreated(), 2);
    EXPECT_TRUE(phone.wait([&] { return phone.recording && phone.plan; }));
}

TEST_F(HostTest, AutorizacaoInterrompidaPorUmaQuedaEPedidaDeNovo) {
    pc.portalSilent = true;
    ASSERT_NO_FATAL_FAILURE(askToPair());
    host->answerPairing(true);
    ASSERT_TRUE(hostSees([&] { return snapshot.screenPhase == ScreenPhase::Asking; }));
    // O aparelho só insiste em uma ligação que chegou a funcionar.
    ASSERT_TRUE(phone.wait([&] { return phone.snapshot.phase == DevicePhase::Connected; }));
    const Endpoint address = loseNetwork();
    ASSERT_TRUE(pc.wait([&] { return pc.screensAlive == 0; }));
    listen(address);
    EXPECT_TRUE(pc.wait([&] { return pc.screensCreated == 2; }));
}

// Uma ligação longa: o Android corta a rede do aplicativo que saiu da frente.
TEST_F(HostTest, AusenciaLongaDoAparelhoSeDesfazQuandoEleVolta) {
    pair();
    shareSensors();
    session()->setFeature(Feature::Playback, true);
    ASSERT_TRUE(phone.wait([&] { return phone.state(Feature::Playback) == FeatureState::On; }));
    device->setForeground(false);
    ASSERT_TRUE(hostSees(
        [&] { return snapshot.features[index(Feature::Playback)].reason == Reason::Background; }));
    const Endpoint address = loseNetwork();
    ASSERT_TRUE(pc.wait([&] { return pc.screensAlive == 0; }));
    ASSERT_TRUE(hostSees([&] { return snapshot.phase == HostPhase::Idle; }));
    // Mandar a pessoa conferir o cabo ou a rede seria enganá-la.
    EXPECT_EQ(now().reason, Reason::Background);

    listen(address);
    device->setForeground(true);
    EXPECT_TRUE(hostSees([&] { return state(Feature::Playback) == FeatureState::On; }));
    EXPECT_TRUE(pc.wait([&] { return pc.capturing && pc.screensAlive == 1; }));
    EXPECT_TRUE(phone.wait([&] { return phone.recording && phone.plan; }));
}

TEST_F(HostTest, EncerrarNoPcDuranteAQuedaImpedeARetomada) {
    pair();
    const Endpoint address = loseNetwork();
    ASSERT_TRUE(hostSees([&] { return snapshot.phase == HostPhase::Waiting; }));
    session()->end(Reason::UserRequest);
    ASSERT_TRUE(hostSees([&] { return snapshot.phase == HostPhase::Idle; }));
    listen(address);
    ASSERT_TRUE(phone.wait([&] { return phone.snapshot.phase == DevicePhase::Idle; }));
    EXPECT_EQ(phone.now().reason, Reason::UserRequest);
    EXPECT_EQ(screensCreated(), 1);
}

TEST_F(HostTest, EncerrarNoPcRemoveTudoEImpedeRetomadaSozinha) {
    pair();
    session()->end(Reason::UserRequest);
    ASSERT_TRUE(pc.wait([&] { return pc.screensAlive == 0; }));
    ASSERT_TRUE(phone.wait([&] { return phone.snapshot.phase == DevicePhase::Idle; }));
    EXPECT_EQ(phone.now().reason, Reason::UserRequest);
    std::this_thread::sleep_for(Millis{500});
    EXPECT_EQ(now().phase, HostPhase::Idle);
    // Reconectar por ação da pessoa funciona e cria uma tela nova.
    device->connect(listener->endpoint(), false);
    ASSERT_TRUE(pc.wait([&] { return pc.capturing; }));
    EXPECT_EQ(screensCreated(), 2);
    pc.read([&] { EXPECT_EQ(pc.screensAlive, 1); });
}

TEST_F(HostTest, PcBloqueadoMantemATelaEOSomEPausaOsSensores) {
    ASSERT_NO_FATAL_FAILURE(shareEverythingByCable());
    host->setPresence(Presence::Locked);
    ASSERT_TRUE(sensorsHeld());
    EXPECT_TRUE(phone.read([&] { return phone.playing; }));
    pc.read([&] { EXPECT_TRUE(pc.capturing); });

    // Sair do aplicativo e voltar traz de novo a tela de bloqueio, e não os sensores.
    device->setForeground(false);
    ASSERT_TRUE(pc.wait([&] { return !pc.capturing; }));
    device->setForeground(true);
    ASSERT_TRUE(pc.wait([&] { return pc.capturing; }));
    ASSERT_TRUE(sensorsHeld());
    pc.read([&] { EXPECT_EQ(pc.cameraOpenings, 1); });
    // Ligado de propósito no aparelho, um deles também espera.
    device->setFeature(Feature::Camera, true);
    ASSERT_TRUE(pc.wait([&] { return pc.cameraOpenings == 2; }));
    ASSERT_TRUE(sensorsHeld());
    // Quem já estava conectado pode voltar de uma queda.
    cutLink();
    ASSERT_TRUE(hostSees([&] { return snapshot.phase == HostPhase::Waiting; }));
    plugCable();
    ASSERT_TRUE(pc.wait([&] { return pc.capturing; }));
    ASSERT_TRUE(sensorsHeld());

    host->setPresence(Presence::Here);
    EXPECT_TRUE(everythingOn());
    EXPECT_TRUE(phone.now().approvals.empty());
    EXPECT_EQ(screensCreated(), 1);
}

TEST_F(HostTest, PcBloqueadoNaoComecaSessaoEOAparelhoEsperaPorEle) {
    pair();
    session()->end(Reason::UserRequest);
    ASSERT_TRUE(phone.wait([&] { return phone.snapshot.phase == DevicePhase::Idle; }));
    host->setPresence(Presence::Locked);
    device->connect(listener->endpoint(), false);
    ASSERT_TRUE(phone.wait([&] { return phone.awaitingUnlock(); }));
    phone.change([&] { phone.phases.clear(); });
    std::this_thread::sleep_for(Millis{1000}); // duas tentativas, pelo menos
    EXPECT_EQ(now().phase, HostPhase::Idle);
    EXPECT_EQ(screensCreated(), 1);
    host->setPresence(Presence::Here);
    EXPECT_TRUE(pc.wait([&] { return pc.capturing; }));
    // Enquanto pergunta de novo, a interface continua dizendo que espera.
    phone.read([&] { EXPECT_EQ(std::ranges::count(phone.phases, DevicePhase::Connecting), 0); });
}

// Ele dorme bloqueado, some da rede e acorda ainda bloqueado.
TEST_F(HostTest, PcQueDormeEncerraASessaoQueVoltaSozinhaNoDesbloqueio) {
    pair();
    shareSensors();
    host->setPresence(Presence::Locked);
    host->setPresence(Presence::Away);
    ASSERT_TRUE(pc.wait([&] { return pc.screensAlive == 0 && !pc.cameraAlive; }));
    ASSERT_TRUE(hostSees([&] { return snapshot.phase == HostPhase::Idle; }));
    EXPECT_EQ(now().reason, Reason::Locked);
    ASSERT_TRUE(phone.wait([&] { return phone.awaitingUnlock(); }));
    const Endpoint address = loseNetwork();
    std::this_thread::sleep_for(Millis{1000});
    EXPECT_TRUE(phone.read([&] { return phone.awaitingUnlock(); }));
    host->setPresence(Presence::Locked);
    listen(address);
    std::this_thread::sleep_for(Millis{1000});
    EXPECT_EQ(now().phase, HostPhase::Idle);
    host->setPresence(Presence::Here);
    EXPECT_TRUE(pc.wait([&] { return pc.capturing && pc.cameraOpen; }));
    EXPECT_TRUE(phone.wait([&] { return phone.recording && phone.plan; }));
}

// O GNOME fecha a tela ao se bloquear, e o aviso do bloqueio pode chegar antes ou depois disso. Às
// vezes o que se percebe primeiro é a captura falhando.
TEST_F(HostTest, TelaFechadaPeloBloqueioVoltaNoDesbloqueio) {
    pair();
    enableTouch();
    const auto cases = {std::pair{true, Reason::Revoked}, std::pair{true, Reason::Internal},
                        std::pair{false, Reason::Revoked}};
    for (const auto& [closedFirst, reason] : cases) {
        if (closedFirst) {
            closeScreenFromDesktop(reason);
            ASSERT_TRUE(hostSees([&] { return snapshot.screenPhase == ScreenPhase::Closed; }));
        }
        host->setPresence(Presence::Locked);
        if (!closedFirst) closeScreenFromDesktop(reason);
        ASSERT_TRUE(phone.wait([&] {
            const FeatureStatus& screen = phone.snapshot.features[index(Feature::Screen)];
            return screen.state == FeatureState::Off && screen.reason == Reason::Locked;
        })) << closedFirst;
        const int screens = screensCreated();
        // Pedida enquanto isso, ela espera: o ambiente a recusaria.
        device->setFeature(Feature::Screen, true);
        // Neste tempo, uma tela encerrada pela pessoa já estaria desmarcada.
        std::this_thread::sleep_for(Millis{closedFirst ? 2200 : 200});
        EXPECT_EQ(screensCreated(), screens);
        host->setPresence(Presence::Here);
        ASSERT_TRUE(phone.wait([&] { return phone.state(Feature::Touch) == FeatureState::On; }))
            << closedFirst;
        EXPECT_EQ(screensCreated(), screens + 1);
    }
}

TEST_F(HostTest, BloqueioDuranteAApresentacaoImpedeASessao) {
    // No cabo, entre a vaga reservada e o início da sessão cabe uma ida e volta até o aparelho.
    const Identity stranger = *Identity::create();
    FakeAuthority person;
    auto [hostEnd, deviceEnd] = channelPair();
    host->accept({.channel = std::move(hostEnd), .route = RouteKind::Usb, .invited = true});
    auto pairing = std::async(std::launch::async, [&, end = std::move(deviceEnd)]() mutable {
        ContactRequest request;
        request.ownName = "Tablet";
        request.allowPairing = true;
        return contactHost(std::move(end), stranger, request, person);
    });
    ASSERT_TRUE(hostSees([&] { return snapshot.pairing.asking; }));
    host->answerPairing(true);
    const Greeting greeting = pairing.get();
    ASSERT_TRUE(greeting.link);
    ASSERT_TRUE(greeting.link->expect<msg::LinkReady>(Micros{5'000'000}));
    host->setPresence(Presence::Locked);
    greeting.link->send(msg::LinkReady{});
    std::array<std::uint8_t, 4096> sink{};
    greeting.link->secure().setReadDeadline(SteadyClock::instance().now() + Micros{3'000'000});
    EXPECT_EQ(greeting.link->secure().read(sink), 0U);
    EXPECT_TRUE(greeting.link->closed());
    EXPECT_EQ(now().phase, HostPhase::Idle);
}

TEST_F(HostTest, PerguntaQueSaiDaTelaERespondidaNaHora) {
    const auto refused = [&] { return phone.snapshot.reason == Reason::PermissionDenied; };
    const auto connecting = [&] { return phone.snapshot.phase != DevicePhase::Idle; };
    askToPair();
    host->setPresence(Presence::Locked);
    ASSERT_TRUE(phone.wait(refused));
    EXPECT_FALSE(now().pairing.asking);
    host->setPresence(Presence::Here);

    askToPair();
    ASSERT_TRUE(phone.wait(connecting));
    host->openPairing(listener->endpoint());
    ASSERT_TRUE(phone.wait(refused));
    // A vaga da pergunta ficou livre, e o código novo já vale.
    device->connect(*Invite::parse(now().pairing.uri));
    EXPECT_TRUE(hostSees([&] { return snapshot.pairing.asking; }));
}

TEST_F(HostTest, PainelLentoNaoRecebeQuadrosQueNaoMostraria) {
    msg::DeviceCapabilities slow;
    slow.panel = {1280, 800};
    slow.refreshHz = 53;
    device->setCapabilities(slow);
    pair();
    pc.read([&] { EXPECT_EQ(pc.streams.back().fps, 53); });
}

TEST_F(HostTest, GirarOAparelhoTrocaOLayoutSemRecriarATela) {
    pair();
    enableTouch();
    device->touch({{1, TouchPhase::Down, {640, 800}}});
    ASSERT_TRUE(pc.wait([&] { return pc.screen->injector->downs.size() == 1; }));
    device->setPanel({1600, 2560}, 320);
    device->setView({1600, 2560});
    ASSERT_TRUE(pc.wait([&] { return pc.streams.size() == 2; }));
    EXPECT_EQ(pc.streams[1].display, (Size{1200, 1920}));
    EXPECT_EQ(screensCreated(), 1);
    EXPECT_GE(pc.screen->injector->cancels, 1);
    ASSERT_TRUE(phone.wait([&] { return phone.screen.display == (Size{1200, 1920}); }));
    device->touch({{2, TouchPhase::Down, {400, 1280}}});
    ASSERT_TRUE(pc.wait([&] { return pc.screen->injector->downs.size() == 2; }));
    EXPECT_NEAR(pc.screen->injector->downs[1].second.x, 0.25, 0.001);
    EXPECT_NEAR(pc.screen->injector->downs[1].second.y, 0.50, 0.001);

    // Com a rotação travada, a tela volta para paisagem e ignora o aparelho.
    session()->setOrientation(Orientation::Landscape);
    ASSERT_TRUE(pc.wait([&] { return pc.streams.size() == 3; }));
    EXPECT_EQ(pc.streams[2].display, (Size{1920, 1200}));
    const std::string id = now().deviceId;
    EXPECT_TRUE(hostSees([&] {
        return saved.devices.contains(id) &&
               saved.devices.at(id).orientation == Orientation::Landscape;
    }));
}

TEST_F(HostTest, TelaNegadaNaoDerrubaASessao) {
    pc.portal = Reason::PermissionDenied;
    pair();
    ASSERT_TRUE(phone.wait([&] {
        return phone.snapshot.features[index(Feature::Screen)].reason == Reason::PermissionDenied;
    }));
    EXPECT_EQ(now().phase, HostPhase::Connected);
    session()->setFeature(Feature::Playback, true);
    EXPECT_TRUE(phone.wait([&] { return phone.playing; }));
    pc.portal = Reason::None;
    session()->setFeature(Feature::Screen, true);
    EXPECT_TRUE(pc.wait([&] { return pc.capturing; }));
}

TEST_F(HostTest, SegundoPlanoPausaMasMantemASaida) {
    pair();
    device->setForeground(false);
    ASSERT_TRUE(pc.wait([&] { return !pc.capturing; }));
    pc.read([&] { EXPECT_EQ(pc.screensAlive, 1); });
    device->setForeground(true);
    ASSERT_TRUE(pc.wait([&] { return pc.capturing; }));
    EXPECT_EQ(screensCreated(), 1);
}

TEST_F(HostTest, MudancasComOAparelhoAusenteValemQuandoEleVolta) {
    pair();
    ASSERT_TRUE(pc.wait([&] { return pc.arrangements == 1; }));
    device->setForeground(false);
    ASSERT_TRUE(pc.wait([&] { return !pc.capturing; }));
    const Placement chosen{2.0, Spot{Side::Left, Align::Center, 0, "DP-1"}};
    session()->arrange(chosen);
    session()->setOrientation(Orientation::Portrait);
    ASSERT_TRUE(hostSees([&] { return snapshot.preferences.placement == chosen; }));
    // Ninguém liga a imagem de um aplicativo que está fora da frente.
    std::this_thread::sleep_for(Millis{300});
    EXPECT_EQ(pc.read([&] { return pc.streams.size(); }), 1U);
    device->setForeground(true);
    EXPECT_TRUE(pc.wait([&] { return pc.arranged == chosen; }));
    EXPECT_TRUE(pc.wait([&] { return pc.streams.back().display == Size{1200, 1920}; }));

    // Se ele não voltar, a escolha também não se perde.
    device->setForeground(false);
    ASSERT_TRUE(pc.wait([&] { return !pc.capturing; }));
    const Placement last{1.0, Spot{Side::Below, Align::End, -40, "DP-1"}};
    session()->arrange(last);
    session()->end(Reason::UserRequest);
    ASSERT_TRUE(hostSees([&] { return snapshot.phase == HostPhase::Idle; }));
    const std::string id = toHex(host->trustedDevices().at(0).id);
    EXPECT_EQ(seen.read([&] { return saved.devices.at(id).placement; }), last);
}

TEST_F(HostTest, TelaDesligadaSaiDoPcENaoVoltaSozinha) {
    pair();
    for (int off = 1; off <= 2; ++off) {
        // Primeiro no aparelho, depois no PC. Sem ninguém para vê-la, uma saída que ficasse
        // prenderia janelas e ponteiro.
        if (off == 1) {
            device->setFeature(Feature::Screen, false);
        } else {
            session()->setFeature(Feature::Screen, false);
        }
        ASSERT_TRUE(pc.wait([&] { return pc.screensAlive == 0; })) << off;
        // Nem um giro nem uma queda a trazem de volta.
        device->setPanel(off == 1 ? Size{1600, 2560} : Size{2560, 1600}, 320);
        std::this_thread::sleep_for(Millis{400});
        const Endpoint address = loseNetwork();
        ASSERT_TRUE(hostSees([&] { return snapshot.phase == HostPhase::Waiting; })) << off;
        listen(address);
        ASSERT_TRUE(hostSees([&] { return snapshot.phase == HostPhase::Connected; })) << off;
        std::this_thread::sleep_for(Millis{400});
        EXPECT_EQ(screensCreated(), off);
        device->setFeature(Feature::Screen, true);
        ASSERT_TRUE(pc.wait([&] { return pc.capturing; })) << off;
        EXPECT_EQ(screensCreated(), off + 1);
    }
}

TEST_F(HostTest, RevogarNoPcEncerraEExigeNovoPareamento) {
    pair();
    const auto peers = host->trustedDevices();
    ASSERT_EQ(peers.size(), 1U);
    host->forget(peers[0].id);
    ASSERT_TRUE(phone.wait([&] { return phone.snapshot.reason == Reason::Revoked; }));
    EXPECT_TRUE(device->trustedHosts().empty());
    EXPECT_TRUE(hostSees([&] { return saved.devices.empty(); }));
    device->connect(listener->endpoint(), false);
    ASSERT_TRUE(phone.wait([&] { return phone.snapshot.reason == Reason::NotPaired; }));
    EXPECT_TRUE(host->trustedDevices().empty());
}

TEST_F(HostTest, VinculoDesfeitoNoAparelhoTambemSaiDoPc) {
    pair();
    const auto hosts = device->trustedHosts();
    ASSERT_EQ(hosts.size(), 1U);
    device->forget(hosts[0].id);
    ASSERT_TRUE(hostSees(
        [&] { return snapshot.phase == HostPhase::Idle && snapshot.reason == Reason::Revoked; }));
    EXPECT_TRUE(host->trustedDevices().empty());
    EXPECT_TRUE(hostSees([&] { return saved.devices.empty(); }));
}

TEST_F(HostTest, RevogacaoComOAparelhoLongeEDescobertaNaProximaConexao) {
    pair();
    device->disconnect();
    ASSERT_TRUE(hostSees([&] { return snapshot.phase == HostPhase::Idle; }));
    host->forget(host->trustedDevices().at(0).id);
    device->connect(listener->endpoint(), false);
    ASSERT_TRUE(phone.wait([&] { return phone.snapshot.reason == Reason::NotPaired; }));
    EXPECT_TRUE(device->trustedHosts().empty());
}

// Quem mantém o lugar enquanto a tela existe é a plataforma. O motor só guarda o que ela conta.
TEST_F(HostTest, TelaNasceNoLugarEOQueMudaDepoisEGuardado) {
    pair();
    ASSERT_TRUE(pc.wait([&] { return pc.capturing; }));
    EXPECT_EQ(pc.read([&] { return pc.arrangedAtStart; }), 1);
    // A janela mostra a escala em uso desde a primeira vez, e não um valor padrão.
    const Placement usual{1.5, atRight()};
    EXPECT_TRUE(hostSees([&] { return snapshot.preferences.placement == usual; }));
    device->setPanel({1600, 2560}, 320);
    device->setView({1600, 2560});
    ASSERT_TRUE(pc.wait([&] { return pc.streams.size() == 2; }));
    EXPECT_EQ(pc.read([&] { return pc.arrangements; }), 1);

    const Placement moved{1.25, Spot{Side::Above, Align::Center, 0, "DP-1"}};
    pc.screen->events.arranged({"Virtual-1", usual, moved, true});
    const std::string id = toHex(host->trustedDevices().at(0).id);
    EXPECT_TRUE(hostSees([&] { return saved.devices.at(id).placement == moved; }));
}

TEST_F(HostTest, PosicaoAjustadaPeloSistemaELembrada) {
    pair();
    ASSERT_TRUE(pc.wait([&] { return pc.arranged.has_value(); }));
    const Placement moved{1.25, Spot{Side::Above, Align::Start, 72, "DP-1"}};
    pc.change([&] { pc.arranged = moved; });
    session()->end(Reason::UserRequest);
    ASSERT_TRUE(hostSees([&] { return snapshot.phase == HostPhase::Idle; }));
    const std::string id = toHex(host->trustedDevices().at(0).id);
    EXPECT_TRUE(hostSees([&] { return saved.devices.at(id).placement == moved; }));
}

// Quem conferia só se o pedido foi aceito dizia que a tela tinha mudado, e ela não saía do lugar.
TEST_F(HostTest, PosicaoRecusadaPeloAmbienteEAvisada) {
    pair();
    ASSERT_TRUE(hostSees([&] { return snapshot.screenOutput == "Virtual-1"; }));
    EXPECT_FALSE(now().misplaced);
    const Placement below{1.25, Spot{Side::Below, Align::Center, 0, "DP-1"}};
    pc.change([&] { pc.obeys = false; });
    session()->arrange(below);
    ASSERT_TRUE(hostSees([&] { return snapshot.misplaced; }));
    // O pedido fica guardado: na próxima conexão ele pode dar certo.
    EXPECT_EQ(now().preferences.placement, below);
    pc.change([&] { pc.obeys = true; });
    session()->arrange(below);
    ASSERT_TRUE(hostSees([&] { return !snapshot.misplaced; }));
    ASSERT_TRUE(pc.wait([&] { return pc.arranged == below; }));
    session()->end(Reason::UserRequest);
    ASSERT_TRUE(hostSees([&] { return snapshot.phase == HostPhase::Idle; }));
    EXPECT_EQ(now().screenOutput, "");
}

TEST_F(HostTest, TelaDuplicadaPelaPessoaContinuaAssimNaProximaConexao) {
    pair();
    ASSERT_TRUE(hostSees([&] { return snapshot.screenOutput == "Virtual-1"; }));
    EXPECT_FALSE(pc.read([&] { return pc.streams.back().mirrored; })) << "ela nasce estendida";
    pc.screen->events.mirrored(true);
    ASSERT_TRUE(hostSees([&] { return snapshot.mirrored; }));
    EXPECT_EQ(now().screenOutput, "") << "ela não tem lugar próprio";
    const std::string id = toHex(host->trustedDevices().at(0).id);
    EXPECT_TRUE(hostSees([&] { return saved.devices.at(id).mirrored; }));

    const std::size_t before = pc.read([&] { return pc.streams.size(); });
    session()->setFeature(Feature::Screen, false);
    ASSERT_TRUE(hostSees([&] { return !snapshot.mirrored; }));
    session()->setFeature(Feature::Screen, true);
    ASSERT_TRUE(pc.wait([&] { return pc.streams.size() > before; }));
    EXPECT_TRUE(pc.read([&] { return pc.streams.back().mirrored; }));
    pc.screen->events.mirrored(false);
    EXPECT_TRUE(hostSees([&] { return !saved.devices.at(id).mirrored; }));
}

TEST_F(HostTest, RespostaDeUmLugarAntigoNaoDesfazOPedidoNovo) {
    pair();
    ASSERT_TRUE(hostSees([&] { return !snapshot.screenOutput.empty(); }));
    const Placement left{1.0, Spot{Side::Left, Align::Start, 0, "DP-1"}};
    session()->arrange(left);
    ASSERT_TRUE(hostSees([&] { return snapshot.preferences.placement == left; }));
    const Placement old{1.0, atRight()};
    pc.screen->events.arranged({"Virtual-1", old, old});
    pc.screen->events.arranged({"Virtual-1", old, std::nullopt});
    session()->setProfile(QualityProfile::Reading); // atendido depois dos dois avisos
    ASSERT_TRUE(hostSees([&] { return snapshot.preferences.profile == QualityProfile::Reading; }));
    EXPECT_EQ(now().preferences.placement, left);
    EXPECT_FALSE(now().misplaced);
}

// Só o lado, como em um pedido pela linha de comando: o ponto exato quem diz é o ambiente.
TEST_F(HostTest, PedidoIncompletoEPreenchidoComOLugarReal) {
    pair();
    ASSERT_TRUE(hostSees([&] { return !snapshot.screenOutput.empty(); }));
    const Placement wanted{1.5, Spot{Side::Below}};
    const Placement real{1.5, Spot{Side::Below, Align::Center, -8, "DP-1"}};
    session()->arrange(wanted);
    ASSERT_TRUE(hostSees([&] { return snapshot.preferences.placement == wanted; }));
    pc.screen->events.arranged({"Virtual-1", wanted, real});
    EXPECT_TRUE(hostSees([&] { return snapshot.preferences.placement == real; }));
}

TEST_F(HostTest, MetricasExportadasNaoTrazemDadosPessoais) {
    pair();
    const std::string report = session()->exportMetrics();
    ASSERT_TRUE(nlohmann::json::accept(report));
    for (const std::string& secret :
         {std::string("Tablet"), std::string("127.0.0.1"), now().deviceId}) {
        EXPECT_EQ(report.find(secret), std::string::npos) << secret;
    }
}

// Quem pediu a sessão ainda pode guardá-la quando o programa fecha ou o aparelho é esquecido.
TEST_F(HostTest, SessaoGuardadaAlemDoMotorNaoFazMaisNada) {
    pair();
    const std::shared_ptr<HostSession> kept = session();
    device.reset();
    listener.reset();
    host.reset();
    EXPECT_EQ(pc.read([&] { return pc.screensAlive; }), 0);
    kept->setFeature(Feature::Playback, true);
    kept->arrange({1.0, std::nullopt}); // nem fica à espera
    EXPECT_EQ(kept->exportMetrics(), "");
}

// ---- Vários aparelhos ----

TEST_F(HostTest, DoisAparelhosFuncionamJuntosSemSeMisturar) {
    pair();
    Extra second("Celular");
    ASSERT_NO_FATAL_FAILURE(connectAlso(second));
    FakeHost& desk = others.at(2);
    ASSERT_TRUE(desk.wait([&] { return desk.capturing; }));
    EXPECT_TRUE(pc.read([&] { return pc.capturing; }));

    // O que se liga em um não chega ao outro.
    shareSensors();
    session(second)->setFeature(Feature::Playback, true);
    ASSERT_TRUE(second.phone.wait([&] { return second.phone.playing; }));
    EXPECT_FALSE(second.phone.sensing());
    EXPECT_FALSE(desk.read([&] { return desk.cameraOpen; }));
    EXPECT_FALSE(phone.read([&] { return phone.playing; }));
    const auto frame = desk.read([&] { return desk.screen->events.frame; });
    frame(keyframeBytes(), Micros{1'000}, true);
    ASSERT_TRUE(second.phone.wait([&] { return second.phone.frames.size() == 1; }));
    EXPECT_TRUE(phone.read([&] { return phone.frames.empty(); }));

    // E o fim de um não interrompe o outro.
    session()->end(Reason::UserRequest);
    ASSERT_TRUE(pc.wait([&] { return pc.screensAlive == 0; }));
    ASSERT_TRUE(phone.wait([&] { return phone.snapshot.phase == DevicePhase::Idle; }));
    seen.read([&] { EXPECT_EQ(of(second).phase, HostPhase::Connected); });
    desk.read([&] { EXPECT_TRUE(desk.capturing); });
    EXPECT_TRUE(second.phone.read([&] { return second.phone.playing; }));
}

// Cada aparelho tem a sua fila, mas o lugar de uma tela depende do das outras.
TEST_F(HostTest, PedidosDeLugarADoisAparelhosChegamNaOrdemFeita) {
    pair();
    Extra second("Celular");
    ASSERT_NO_FATAL_FAILURE(connectAlso(second));
    FakeHost& desk = others.at(2);
    ASSERT_TRUE(desk.wait([&] { return desk.capturing; }));
    const Placement left{1.0, Spot{Side::Left, Align::Start, 0, "DP-1"}};
    const Placement above{1.0, Spot{Side::Above, Align::Start, 0, "multidisplay:1"}};
    pc.slowness = Millis{150};
    session()->setProfile(QualityProfile::Fluidity);
    session()->arrange(left);
    EXPECT_EQ(pc.read([&] { return pc.arranged; }), left) << "o segundo pedido passaria na frente";
    session(second)->arrange(above);
    EXPECT_EQ(desk.read([&] { return desk.arranged; }), above);
}

TEST_F(HostTest, QuintoAparelhoERecusadoEOsDoisLadosSabemPorQue) {
    pair();
    std::list<Extra> more;
    for (const char* name : {"Dois", "Três", "Quatro"}) {
        ASSERT_NO_FATAL_FAILURE(connectAlso(more.emplace_back(name)));
    }
    Extra fifth("Cinco");
    ASSERT_NO_FATAL_FAILURE(pairAlso(fifth));
    ASSERT_TRUE(fifth.phone.wait([&] { return fifth.phone.snapshot.reason == Reason::Busy; }));
    ASSERT_TRUE(hostSees([&] { return all.failures.contains(""); }));
    EXPECT_EQ(failure(""), Reason::Busy);
    // O código usado não pode continuar na tela.
    EXPECT_TRUE(now().pairing.uri.empty());

    // Basta um sair para haver lugar.
    session(more.front())->end(Reason::UserRequest);
    ASSERT_TRUE(hostSees([&] { return of(more.front()).phase == HostPhase::Idle; }));
    fifth.device->connect(listener->endpoint(), false);
    EXPECT_TRUE(hostSees([&] { return of(fifth).phase == HostPhase::Connected; }));
    EXPECT_EQ(failure(""), Reason::None);
}

// O número está no nome da câmera e do microfone, que ficam escolhidos nos outros programas.
TEST_F(HostTest, NumeroDoAparelhoSoFicaLivreQuandoEleEEsquecido) {
    pair();
    Extra second("Celular");
    ASSERT_NO_FATAL_FAILURE(connectAlso(second));
    seen.read([&] {
        EXPECT_EQ(snapshot.number, 1);
        EXPECT_EQ(of(second).number, 2);
    });
    // Outra execução, com as conexões na ordem inversa.
    settings = seen.read([&] { return saved; });
    restartBoth();
    second.device->connect(listener->endpoint(), false);
    ASSERT_TRUE(hostSees([&] { return of(second).phase == HostPhase::Connected; }));
    device->connect(listener->endpoint(), false);
    ASSERT_TRUE(hostSees([&] { return snapshot.phase == HostPhase::Connected; }));
    seen.read([&] {
        EXPECT_EQ(snapshot.number, 1);
        EXPECT_EQ(of(second).number, 2);
        EXPECT_EQ(all.sessions.at(0).number, 1);
    });

    host->forget(tablet.id());
    ASSERT_TRUE(hostSees([&] { return erased == std::vector{1}; }));
    EXPECT_EQ(host->session(tablet.id()), nullptr);
    Extra third("Terceiro");
    ASSERT_NO_FATAL_FAILURE(connectAlso(third));
    seen.read([&] {
        EXPECT_EQ(of(third).number, 1);
        EXPECT_EQ(all.sessions.size(), 2U);
    });
}

TEST_F(HostTest, PerguntasDeDoisCabosAparecemUmaPorVez) {
    Extra first("Primeiro");
    Extra second("Segundo");
    plugAlso(first, "1-1", true);
    ASSERT_TRUE(hostSees([&] { return snapshot.pairing.asking; }));
    plugAlso(second, "1-2", true);
    const auto comparing = [](Extra& other) {
        return other.phone.wait(
            [&] { return other.phone.snapshot.phase == DevicePhase::ComparingCode; });
    };
    ASSERT_TRUE(comparing(first));
    ASSERT_TRUE(comparing(second));
    std::this_thread::sleep_for(Millis{200});
    const PairingView shown = now().pairing;
    EXPECT_EQ(shown.name, "Primeiro");
    EXPECT_EQ(shown.origin, "1-1");
    EXPECT_EQ(shown.code, first.phone.now().pairingCode);

    // O segundo clique de quem clicou duas vezes não responde à pergunta seguinte.
    first.device->answerPairing(true);
    host->answerPairing(true);
    ASSERT_TRUE(hostSees([&] { return !snapshot.pairing.asking; }));
    host->answerPairing(true);
    ASSERT_TRUE(hostSees([&] { return snapshot.pairing.name == "Segundo"; }));
    EXPECT_EQ(now().pairing.code, second.phone.now().pairingCode);
    std::this_thread::sleep_for(Millis{300});
    EXPECT_TRUE(now().pairing.asking);
    second.device->answerPairing(true);
    host->answerPairing(true);
    EXPECT_TRUE(hostSees([&] {
        return of(first).phase == HostPhase::Connected && of(second).phase == HostPhase::Connected;
    }));
}

TEST_F(HostTest, CaboSemConviteNaoPareiaEOErroFicaNaPortaDele) {
    pair();
    Extra stranger("Outro");
    plugAlso(stranger, "1-2", false);
    ASSERT_TRUE(hostSees([&] { return all.failures.contains("1-2"); }));
    EXPECT_EQ(failure("1-2"), Reason::NotPaired);
    EXPECT_EQ(failure(""), Reason::None);
    seen.read([&] { EXPECT_EQ(snapshot.phase, HostPhase::Connected); });
    host->cancel("1-2");
    EXPECT_TRUE(hostSees([&] { return all.failures.empty(); }));
}

TEST_F(HostTest, DesistirDeUmCaboNaoViraErro) {
    auto [hostEnd, silent] = channelPair();
    host->accept(
        {.channel = std::move(hostEnd), .route = RouteKind::Usb, .origin = "1-1", .invited = true});
    std::this_thread::sleep_for(Millis{100});
    host->cancel("1-1");
    std::array<std::uint8_t, 16> buffer{};
    silent->setReadDeadline(SteadyClock::instance().now() + Micros{3'000'000});
    EXPECT_EQ(silent->read(buffer), 0U);
    EXPECT_TRUE(silent->closed());
    std::this_thread::sleep_for(Millis{200});
    EXPECT_EQ(failure("1-1"), Reason::None);
}

TEST_F(HostTest, AparelhoPorPertoApareceNaListaEConectaQuandoChamado) {
    pair();
    session()->end(Reason::UserRequest);
    ASSERT_TRUE(phone.wait([&] { return phone.snapshot.phase == DevicePhase::Idle; }));
    const std::vector<KnownHost> known{{computer.id(), listener->endpoint()}};
    device->standBy(known);
    ASSERT_TRUE(hostSees([&] { return all.nearby.size() == 1; }));
    seen.read([&] {
        EXPECT_EQ(all.nearby[0].deviceId, toHex(tablet.id()));
        EXPECT_EQ(all.nearby[0].name, "Tablet");
        EXPECT_FALSE(all.nearby[0].invited);
        // Estar por perto não é uma sessão, e ele não a pediu.
        EXPECT_EQ(snapshot.phase, HostPhase::Idle);
    });
    // Quem sai da frente do aplicativo deixa de estar à disposição.
    device->setForeground(false);
    ASSERT_TRUE(hostSees([&] { return all.nearby.empty(); }));
    device->setForeground(true);
    ASSERT_TRUE(hostSees([&] { return all.nearby.size() == 1; }));

    host->invite(tablet.id());
    ASSERT_TRUE(hostSees([&] { return snapshot.phase == HostPhase::Connected; }));
    EXPECT_TRUE(pc.wait([&] { return pc.capturing; }));
    seen.read([&] { EXPECT_TRUE(all.nearby.empty()); });
    // E, quando a sessão termina, volta a ficar por perto sem ninguém pedir.
    session()->end(Reason::UserRequest);
    EXPECT_TRUE(hostSees([&] { return all.nearby.size() == 1; }));
}

TEST_F(HostTest, AparelhoEsquecidoSaiDaListaEEsqueceOPc) {
    pair();
    device->disconnect();
    device->standBy({{computer.id(), listener->endpoint()}});
    ASSERT_TRUE(hostSees([&] { return all.nearby.size() == 1; }));
    host->forget(tablet.id());
    ASSERT_TRUE(hostSees([&] { return all.nearby.empty(); }));
    // Na próxima vez que ele se apresentar, ouve que não é mais conhecido.
    device->setForeground(false);
    device->setForeground(true);
    for (int i = 0; i < 100 && !device->trustedHosts().empty(); ++i) {
        std::this_thread::sleep_for(Millis{50});
    }
    EXPECT_TRUE(device->trustedHosts().empty());
    EXPECT_TRUE(seen.read([&] { return all.nearby.empty(); }));
    // Ninguém tentou se conectar: não há erro a mostrar.
    EXPECT_EQ(failure(""), Reason::None);
}

TEST_F(HostTest, RedeDesligadaDispensaQuemEstavaPorPerto) {
    pair();
    device->disconnect();
    device->standBy({{computer.id(), listener->endpoint()}});
    ASSERT_TRUE(hostSees([&] { return all.nearby.size() == 1; }));
    listener.reset();
    host->cancel("");
    EXPECT_TRUE(hostSees([&] { return all.nearby.empty(); }));
    EXPECT_EQ(failure(""), Reason::None);
}

TEST_F(HostTest, QrCodeSoFechaParaQuemChegaDeProposito) {
    pair();
    Extra second("Celular");
    ASSERT_NO_FATAL_FAILURE(connectAlso(second));
    host->openPairing(listener->endpoint());
    ASSERT_TRUE(hostSees([&] { return !snapshot.pairing.uri.empty(); }));
    // `lan` é o último canal: cai o segundo aparelho, que volta por conta própria.
    seen.read([&] { return lan; })->close();
    ASSERT_TRUE(hostSees([&] { return of(second).phase == HostPhase::Waiting; }));
    ASSERT_TRUE(hostSees([&] { return of(second).phase == HostPhase::Connected; }));
    EXPECT_FALSE(now().pairing.uri.empty());
    second.device->disconnect();
    ASSERT_TRUE(hostSees([&] { return of(second).phase == HostPhase::Idle; }));
    second.device->connect(listener->endpoint(), false);
    EXPECT_TRUE(hostSees([&] { return snapshot.pairing.uri.empty(); }));
}

TEST_F(HostTest, BloqueioEParadaValemParaTodosOsAparelhos) {
    pair();
    Extra second("Celular");
    ASSERT_NO_FATAL_FAILURE(connectAlso(second));
    ASSERT_TRUE(others.at(2).wait([&] { return others.at(2).capturing; }));
    const auto touching = [](FakePlatform& p) {
        return p.wait([&] { return p.state(Feature::Touch) == FeatureState::On; });
    };
    const auto resting = [](FakePlatform& p, Reason reason) {
        return p.wait([&] {
            const FeatureStatus& touch = p.snapshot.features[index(Feature::Touch)];
            return touch.state == FeatureState::Off && touch.reason == reason;
        });
    };
    enableTouch();
    session(second)->setFeature(Feature::Touch, true);
    ASSERT_TRUE(touching(second.phone));
    host->setPresence(Presence::Locked);
    EXPECT_TRUE(resting(phone, Reason::Locked));
    EXPECT_TRUE(resting(second.phone, Reason::Locked));
    host->setPresence(Presence::Here);
    ASSERT_TRUE(touching(phone));
    ASSERT_TRUE(touching(second.phone));
    host->stopSharing();
    EXPECT_TRUE(resting(phone, Reason::UserRequest));
    EXPECT_TRUE(resting(second.phone, Reason::UserRequest));

    // Quem chega com o computador bloqueado espera, sem atrapalhar quem já estava.
    host->setPresence(Presence::Locked);
    session()->end(Reason::UserRequest);
    ASSERT_TRUE(phone.wait([&] { return phone.snapshot.phase == DevicePhase::Idle; }));
    device->connect(listener->endpoint(), false);
    EXPECT_TRUE(phone.wait([&] { return phone.awaitingUnlock(); }));
    seen.read([&] { EXPECT_EQ(of(second).phase, HostPhase::Connected); });

    listener.reset();
    host.reset();
    EXPECT_TRUE(
        second.phone.wait([&] { return second.phone.snapshot.phase == DevicePhase::Idle; }));
    EXPECT_EQ(others.at(2).read([&] { return others.at(2).screensAlive; }), 0);
}
