// Motor do aparelho contra um PC mínimo, por conexões reais.
#include <algorithm>
#include <fstream>
#include <future>

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include "../transport/link_fixture.hpp"
#include "fake_device.hpp"
#include "md/device/engine.hpp"
#include "md/transport/cable_transport.hpp"
#include "md/transport/webrtc_transport.hpp"

using namespace md;
using namespace md::test;

namespace {

// Faz um PC de hoje falar como os de antes da 0.1.4, que não diziam o que está marcado.
class OldVersion final : public Transport {
  public:
    explicit OldVersion(std::unique_ptr<Transport> inner) : inner_(std::move(inner)) {}
    void start(TransportListener& listener) override { inner_->start(listener); }
    void close() override { inner_->close(); }
    bool sendControl(BytesView data) override {
        auto message = *msg::decodeSession(data);
        if (auto* update = std::get_if<msg::FeatureUpdate>(&message)) update->wanted.reset();
        return inner_->sendControl(msg::encode(message));
    }
    bool sendFeedback(BytesView data) override { return inner_->sendFeedback(data); }
    bool sendTouch(BytesView data, bool droppable) override {
        return inner_->sendTouch(data, droppable);
    }
    bool sendMedia(Message&& message) override { return inner_->sendMedia(std::move(message)); }
    void discard(StreamId stream) override { inner_->discard(stream); }
    void setTargetBitrate(StreamId stream, std::uint32_t bps) override {
        inner_->setTargetBitrate(stream, bps);
    }
    void setLinkLimit(StreamId stream, LinkLimit limit) override {
        inner_->setLinkLimit(stream, limit);
    }
    Micros backlog(StreamId stream) const override { return inner_->backlog(stream); }
    ReceiveCounters received(StreamId stream) const override { return inner_->received(stream); }
    SendStats takeSendStats(StreamId stream) override { return inner_->takeSendStats(stream); }
    RouteKind route() const override { return inner_->route(); }

  private:
    std::unique_ptr<Transport> inner_;
};

// PC de teste: aceita o aparelho e expõe a sessão. Lembra o que estava marcado, mas só liga o que o
// aparelho pedir.
class MiniHost final : public SessionObserver, public Observed {
  public:
    ~MiniHost() override { drop(); }

    void accept(std::unique_ptr<ByteChannel> channel, RouteKind route) {
        Greeting greeting = receiveDevice(std::move(channel), identity, "PC", window, authority);
        if (!greeting.link) return;
        if (greeting.standby) {
            change([&] { ++nearby; });
            keepNearby(*greeting.link, called);
            return change([&] { --nearby; });
        }
        if (locked) {
            greeting.link->send(msg::LinkReject{Reason::Locked});
            greeting.link->close();
            return change([&] { refused.push_back(greeting.resume); });
        }
        if (beforeSession) beforeSession();
        std::unique_ptr<Transport> transport;
        if (route == RouteKind::Usb) {
            if (enterCable(*greeting.link, Role::Host) != Reason::None) return;
            auto [link, rest] = greeting.link->release();
            transport = std::make_unique<CableTransport>(std::move(link), std::move(rest));
        } else {
            transport = std::make_unique<WebRtcTransport>(
                std::move(greeting.link), LanRoute{Role::Host, "127.0.0.1", "127.0.0.1"});
        }
        if (oldVersion) transport = std::make_unique<OldVersion>(std::move(transport));
        change([&] { resumed = greeting.resume; });
        run([&] {
            const auto last = states;
            session = std::make_unique<Session>(Role::Host, executor, std::move(transport), *this);
            for (const Feature f : {Feature::Screen, Feature::Touch, Feature::Playback}) {
                session->features().setAvailable(f, true);
                session->features().mark(f, last[index(f)].wanted && !oldVersion);
            }
            msg::HostCapabilities capabilities;
            capabilities.cameraName = "MultiDisplay Camera";
            session->start(capabilities);
        });
    }
    void drop() {
        run([&] { session.reset(); });
    }
    template <class F>
    void run(F&& task) {
        std::promise<void> done;
        executor.post([&] {
            task();
            done.set_value();
        });
        done.get_future().wait();
    }

    void onSessionMessage(const msg::SessionMessage& m) override {
        change([&] { messages.push_back(m); });
    }
    void onFeatureChanged(Feature f, FeatureStatus s) override {
        change([&] { states[index(f)] = s; });
    }
    void onApprovalNeeded(Feature f) override { session->features().resolveApproval(f, true); }
    void onSuspended() override {}
    void onResumed() override {}
    void onSessionClosed(Reason r) override {
        change([&] { closed = r; });
    }
    void onTouchData(BytesView d) override {
        change([&] { touches.push_back(*decodeTouch(d)); });
    }
    void onMedia(Message&& m) override {
        change([&] { media.push_back(std::move(m)); });
    }
    void onKeyframeNeeded(StreamId) override {}

    template <class T>
    [[nodiscard]] int count() const {
        return static_cast<int>(std::ranges::count_if(
            messages, [](const auto& m) { return std::holds_alternative<T>(m); }));
    }

    bool oldVersion = false;
    std::atomic<bool> locked{false};
    std::atomic<bool> called{false};     // chama quem estiver por perto
    int nearby = 0;                      // aparelhos que avisaram estar por perto
    std::vector<bool> refused;           // se cada recusa foi a uma retomada
    std::function<void()> beforeSession; // com o aparelho já aceito e a rota ainda fechada
    Identity identity = *Identity::create();
    PairingWindow window{SteadyClock::instance()};
    FakeAuthority authority;
    ThreadExecutor executor{"pc"};
    std::unique_ptr<Session> session;
    std::vector<msg::SessionMessage> messages;
    std::array<FeatureStatus, kFeatureCount> states{};
    std::vector<TouchFrame> touches;
    std::vector<Message> media;
    std::optional<Reason> closed;
    bool resumed = false;
};

class EngineTest : public testing::Test {
  protected:
    EngineTest() {
        startEngine();
        listen({"127.0.0.1", 0});
    }
    ~EngineTest() override {
        engine.reset();
        listener.reset();
    }
    // Abre o aplicativo com o que ele tiver gravado antes.
    void startEngine() {
        engine.emplace(DeviceEngine::Config{identity, "Tablet", saved,
                                            [this](const std::string& json) {
                                                saved = json;
                                                return true;
                                            }},
                       platform);
        msg::DeviceCapabilities capabilities;
        capabilities.panel = {2000, 1200};
        capabilities.decoder = {{1920, 1088}, 60, true};
        capabilities.encoder = {{1920, 1080}, 30, true};
        capabilities.frontCamera = true;
        capabilities.microphone = true;
        engine->setCapabilities(capabilities);
        engine->setView({2000, 1200});
    }
    // O PC passa a atender neste endereço; a porta zero deixa o sistema escolher.
    void listen(const Endpoint& address) {
        listener = TcpListener::open(address, {},
                                     [this](std::unique_ptr<ByteChannel> channel, const auto&) {
                                         host.accept(std::move(channel), RouteKind::Lan);
                                     });
    }
    // Conecta pela rede com QR Code.
    void connectLan() {
        engine->connect(
            Invite{listener->endpoint(), host.window.open(), host.identity.fingerprint()});
        ASSERT_TRUE(
            platform.wait([&] { return platform.snapshot.phase == DevicePhase::Connected; }));
        // O som é a última função que o PC anuncia; antes disso, um pedido seria ignorado.
        ASSERT_TRUE(
            platform.wait([&] { return platform.state(Feature::Playback) == FeatureState::Off; }));
        ASSERT_TRUE(host.wait(
            [&] { return host.states[index(Feature::Camera)].state == FeatureState::Off; }));
    }
    void configureScreen(std::uint32_t generation) {
        host.run([&] {
            host.session->features().turnOn(Feature::Screen);
            host.session->setScreenGeneration(generation);
            msg::ScreenConfig config;
            config.generation = generation;
            config.layout = generation;
            config.display = {2000, 1200};
            config.video = {2000, 1200};
            config.fps = 60;
            host.session->send(config);
        });
        ASSERT_TRUE(platform.wait([&] { return platform.screen.generation == generation; }));
    }

    // O PC pede e a pessoa no aparelho permite.
    void grant(Feature sensor) {
        host.run([&] { host.session->features().turnOn(sensor); });
        ASSERT_TRUE(platform.wait([&] { return !platform.snapshot.approvals.empty(); }));
        engine->answerApproval(sensor, true);
        ASSERT_TRUE(platform.wait([&] { return platform.state(sensor) == FeatureState::On; }));
        ASSERT_TRUE(
            host.wait([&] { return host.states[index(sensor)].state == FeatureState::On; }));
    }
    [[nodiscard]] bool wanted(Feature feature) {
        return platform.now().features[index(feature)].wanted;
    }

    FakePlatform platform;
    MiniHost host;
    Identity identity = *Identity::create();
    std::string saved = "[]";
    std::optional<DeviceEngine> engine;
    std::unique_ptr<TcpListener> listener;
};

} // namespace

TEST_F(EngineTest, PareiaPorQrEGuardaOPc) {
    connectLan();
    EXPECT_EQ(platform.now().hostName, "PC");
    EXPECT_EQ(platform.now().host.cameraName, "MultiDisplay Camera");
    EXPECT_NE(saved.find(toHex(host.identity.fingerprint())), std::string::npos);
    const auto json = nlohmann::json::parse(toJson(platform.now()));
    EXPECT_EQ(json["phase"], "connected");
    EXPECT_EQ(json["host_id"], toHex(host.identity.fingerprint()));
    EXPECT_EQ(json["address"], listener->endpoint().toString());
    EXPECT_EQ(json["features"]["camera"]["state"], "off");
}

TEST_F(EngineTest, TelaMedidaDuranteAConexaoChegaAoPc) {
    host.beforeSession = [&] {
        std::this_thread::sleep_for(Millis{300}); // a apresentação antiga já está pronta para sair
        engine->setPanel({1200, 2000}, 320);
        std::this_thread::sleep_for(Millis{100});
    };
    connectLan();
    // Num computador ocupado, a medida nova ainda alcança a própria apresentação.
    EXPECT_TRUE(host.wait([&] {
        Size known;
        for (const msg::SessionMessage& message : host.messages) {
            if (const auto* first = std::get_if<msg::DeviceCapabilities>(&message)) {
                known = first->panel;
            } else if (const auto* changed = std::get_if<msg::PanelChanged>(&message)) {
                known = changed->panel;
            }
        }
        return known == Size{1200, 2000};
    }));
}

TEST_F(EngineTest, ConexaoQueTerminaEmSegundoPlanoNaoLigaNada) {
    host.beforeSession = [&] { engine->setForeground(false); };
    connectLan();
    for (const Feature feature : {Feature::Screen, Feature::Playback}) {
        host.run([&] { host.session->features().turnOn(feature); });
        EXPECT_TRUE(
            host.wait([&] { return host.states[index(feature)].state == FeatureState::Off; }));
    }
    EXPECT_FALSE(platform.now().features[index(Feature::Playback)].state == FeatureState::On);
    // De volta ao aplicativo, a imagem aparece sem outra ação.
    engine->setForeground(true);
    EXPECT_TRUE(
        host.wait([&] { return host.states[index(Feature::Screen)].state == FeatureState::On; }));
}

TEST_F(EngineTest, CaboMostraONumeroEEsperaAPessoa) {
    (void)host.window.open();
    auto [a, b] = channelPair();
    std::thread accepting(
        [&, end = std::move(a)]() mutable { host.accept(std::move(end), RouteKind::Usb); });
    engine->connect(std::move(b), true);
    ASSERT_TRUE(
        platform.wait([&] { return platform.snapshot.phase == DevicePhase::ComparingCode; }));
    const std::string shown = platform.now().pairingCode;
    EXPECT_EQ(shown.size(), 6U);
    engine->answerPairing(true);
    EXPECT_TRUE(platform.wait([&] { return platform.snapshot.phase == DevicePhase::Connected; }));
    EXPECT_EQ(platform.now().pairingCode, "");
    accepting.join();
    // Os dois lados mostraram o mesmo número.
    EXPECT_EQ(shown, host.authority.lastCode);
}

// Com o canal anterior ainda aberto, o Android recusaria o próximo, e só reabrir o aplicativo
// resolveria.
TEST_F(EngineTest, CaboFicaLivreParaAProximaConexao) {
    const auto open = std::make_shared<std::atomic<int>>(0);
    const auto plug = [&] {
        auto [pc, device] = channelPair();
        engine->connect(std::make_unique<CountedChannel>(std::move(device), open), true);
        return std::move(pc);
    };
    plug().reset(); // ninguém atende do outro lado
    ASSERT_TRUE(platform.wait([&] { return platform.snapshot.reason == Reason::LinkLost; }));
    EXPECT_EQ(*open, 0);

    (void)host.window.open();
    std::thread accepting(
        [&, end = plug()]() mutable { host.accept(std::move(end), RouteKind::Usb); });
    ASSERT_TRUE(
        platform.wait([&] { return platform.snapshot.phase == DevicePhase::ComparingCode; }));
    engine->answerPairing(true);
    ASSERT_TRUE(platform.wait([&] { return platform.snapshot.phase == DevicePhase::Connected; }));
    accepting.join();
    engine->disconnect();
    ASSERT_TRUE(platform.wait([&] { return platform.snapshot.phase == DevicePhase::Idle; }));
    EXPECT_EQ(*open, 0);
}

TEST_F(EngineTest, RecusaOuPcAusenteExplicamOMotivo) {
    engine->connect(Endpoint{"127.0.0.1", 1}, false);
    ASSERT_TRUE(platform.wait([&] { return platform.snapshot.reason == Reason::Unreachable; }));
    engine->connect(listener->endpoint(), false);
    ASSERT_TRUE(platform.wait([&] { return platform.snapshot.reason == Reason::NotPaired; }));
    EXPECT_EQ(platform.now().phase, DevicePhase::Idle);
}

TEST_F(EngineTest, TelaSoChegaDepoisDeConfigurada) {
    connectLan();
    configureScreen(3);
    ASSERT_TRUE(host.wait([&] { return host.count<msg::ScreenConfigAck>() == 1; }));
    Message frame;
    frame.stream = StreamId::Screen;
    frame.generation = 3;
    frame.captureUs = 1;
    frame.keyframe = true;
    frame.payload = keyframeBytes();
    const Bytes expected = frame.payload;
    ASSERT_TRUE(host.session->sendMedia(std::move(frame)));
    ASSERT_TRUE(platform.wait([&] { return platform.frames.size() == 1; }));
    EXPECT_EQ(platform.frames[0].payload, expected);
}

TEST_F(EngineTest, CameraPedidaPeloPcDependeDaPessoa) {
    connectLan();
    host.run([&] { host.session->features().turnOn(Feature::Camera); });
    ASSERT_TRUE(platform.wait([&] { return !platform.snapshot.approvals.empty(); }));
    EXPECT_FALSE(platform.sensing());
    engine->answerApproval(Feature::Camera, true);
    ASSERT_TRUE(platform.wait([&] { return platform.plan.has_value(); }));
    const CameraPlan plan = platform.read([&] { return *platform.plan; });
    EXPECT_EQ(plan.video, (Size{1280, 720}));
    ASSERT_TRUE(host.wait([&] { return host.count<msg::CameraConfig>() == 1; }));
    Bytes data = keyframeBytes();
    EXPECT_TRUE(engine->sendCameraFrame(plan.epoch, Bytes(data), Micros{5}, true));
    ASSERT_TRUE(host.wait([&] { return host.media.size() == 1; }));

    engine->setFeature(Feature::Camera, false);
    ASSERT_TRUE(platform.wait([&] { return !platform.plan; }));
    EXPECT_FALSE(engine->sendCameraFrame(plan.epoch, std::move(data), Micros{6}, true));
}

TEST_F(EngineTest, PerguntaSaiDaTelaQuandoOPcDesisteOuOAplicativoSaiDaFrente) {
    connectLan();
    const auto request = [&](bool on) {
        host.run([&] {
            FeatureBoard& features = host.session->features();
            on ? features.turnOn(Feature::Camera) : features.turnOff(Feature::Camera);
        });
    };
    const auto asking = [&] { return !platform.snapshot.approvals.empty(); };
    request(true);
    ASSERT_TRUE(platform.wait(asking));
    request(false);
    EXPECT_TRUE(platform.wait([&] { return !asking(); }));

    request(true);
    ASSERT_TRUE(platform.wait(asking));
    engine->setForeground(false);
    // O PC sabe por que ninguém respondeu, com ou sem a pergunta já feita.
    const auto away = [&] {
        const FeatureStatus& camera = host.states[index(Feature::Camera)];
        return camera.state == FeatureState::Off && camera.reason == Reason::Background;
    };
    EXPECT_TRUE(host.wait(away));
    request(true);
    EXPECT_TRUE(host.wait(away));
    engine->setForeground(true);
    request(true);
    EXPECT_TRUE(platform.wait(asking));
}

TEST_F(EngineTest, CameraNaoLigaEnquantoOAparelhoEstiverQuenteDemais) {
    connectLan();
    const auto refused = [&] {
        const FeatureStatus& camera = host.states[index(Feature::Camera)];
        return camera.state == FeatureState::Off && camera.reason == Reason::Thermal;
    };
    const auto requestFromHost = [&] {
        host.run([&] { host.session->features().turnOn(Feature::Camera); });
    };
    // O calor chega com a pergunta na tela: a resposta "sim" vem tarde demais.
    requestFromHost();
    ASSERT_TRUE(platform.wait([&] { return !platform.snapshot.approvals.empty(); }));
    engine->setThermal(5);
    engine->answerApproval(Feature::Camera, true);
    EXPECT_TRUE(host.wait(refused));
    // Já quente, um pedido novo nem chega a perguntar.
    requestFromHost();
    EXPECT_TRUE(host.wait(refused));
    engine->setFeature(Feature::Camera, true);
    EXPECT_TRUE(platform.wait([&] {
        const FeatureStatus& camera = platform.snapshot.features[index(Feature::Camera)];
        return camera.reason == Reason::Thermal && camera.wanted;
    }));
    EXPECT_TRUE(platform.now().approvals.empty());
    EXPECT_FALSE(platform.sensing());

    // Marcada, ela liga sozinha quando o calor passa, e não assim que ele alivia um pouco.
    engine->setThermal(4);
    std::this_thread::sleep_for(Millis{200});
    EXPECT_FALSE(platform.sensing());
    engine->setThermal(3);
    EXPECT_TRUE(platform.wait([&] { return platform.plan.has_value(); }));
    engine->setThermal(5);
    EXPECT_TRUE(platform.wait([&] { return !platform.plan; }));
    EXPECT_TRUE(host.wait(refused));
    EXPECT_TRUE(wanted(Feature::Camera));
}

TEST_F(EngineTest, PermissaoEDadaUmaVezSo) {
    connectLan();
    ASSERT_NO_FATAL_FAILURE(grant(Feature::Camera));
    const auto requestFromHost = [&] {
        // Enquanto o PC não souber que ela ligou e já desligou, não há o que pedir.
        FeatureStatus current;
        ASSERT_TRUE(platform.wait([&] {
            current = platform.snapshot.features[index(Feature::Camera)];
            return current.state == FeatureState::Off;
        }));
        ASSERT_TRUE(host.wait([&] { return host.states[index(Feature::Camera)] == current; }));
        host.run([&] { host.session->features().turnOn(Feature::Camera); });
    };
    engine->setFeature(Feature::Camera, false);
    ASSERT_TRUE(platform.wait([&] { return !platform.plan; }));
    requestFromHost();
    EXPECT_TRUE(platform.wait([&] { return platform.plan.has_value(); }));

    // Fora da vista, o pedido fica marcado e a câmera só liga na volta.
    engine->setFeature(Feature::Camera, false);
    engine->setForeground(false);
    ASSERT_TRUE(platform.wait([&] { return !platform.plan; }));
    requestFromHost();
    ASSERT_TRUE(host.wait([&] {
        const FeatureStatus& camera = host.states[index(Feature::Camera)];
        return camera.reason == Reason::Background && camera.wanted;
    }));
    EXPECT_FALSE(platform.sensing());
    engine->setForeground(true);
    EXPECT_TRUE(platform.wait([&] { return platform.plan.has_value(); }));
    // A permissão da câmera não serve para o microfone.
    host.run([&] { host.session->features().turnOn(Feature::Microphone); });
    ASSERT_TRUE(platform.wait([&] { return !platform.snapshot.approvals.empty(); }));

    // Retirada a permissão, ela desliga e o próximo pedido volta a perguntar.
    engine->askAgain(host.identity.fingerprint());
    ASSERT_TRUE(platform.wait([&] {
        return !platform.plan && platform.snapshot.approvals.empty() &&
               !platform.snapshot.features[index(Feature::Camera)].wanted;
    }));
    requestFromHost();
    EXPECT_TRUE(platform.wait([&] { return !platform.snapshot.approvals.empty(); }));
    EXPECT_FALSE(platform.sensing());
}

TEST_F(EngineTest, PermissaoNegadaPeloAndroidRetiraADoPc) {
    connectLan();
    ASSERT_NO_FATAL_FAILURE(grant(Feature::Camera));
    const auto choice = [&] {
        return engine->trustedHosts().at(0).choices[index(Feature::Camera)];
    };
    EXPECT_EQ(choice(), (Choice{true, true}));
    engine->interrupted(Feature::Camera, Reason::PermissionDenied);
    ASSERT_TRUE(platform.wait([&] { return !platform.plan; }));
    EXPECT_EQ(choice(), (Choice{false, false}));
}

TEST_F(EngineTest, SensoresMarcadosVoltamComOAplicativoReaberto) {
    connectLan();
    ASSERT_NO_FATAL_FAILURE(grant(Feature::Camera));
    engine->setFeature(Feature::Microphone, true);
    ASSERT_TRUE(platform.wait([&] { return platform.recording && platform.plan; }));
    for (const bool marked : {true, false}) {
        engine.reset();
        ASSERT_TRUE(platform.wait([&] { return !platform.recording && !platform.plan; }));
        platform.change([&] { platform.snapshot = {}; });
        startEngine();
        engine->connect(listener->endpoint(), false);
        ASSERT_TRUE(platform.wait([&] {
            return platform.snapshot.phase == DevicePhase::Connected &&
                   platform.state(Feature::Playback) != FeatureState::Unavailable;
        }));
        if (marked) {
            EXPECT_TRUE(platform.wait([&] { return platform.recording && platform.plan; }));
            EXPECT_TRUE(platform.now().approvals.empty());
            engine->setFeature(Feature::Microphone, false);
            engine->setFeature(Feature::Camera, false);
            ASSERT_TRUE(platform.wait([&] { return !platform.recording && !platform.plan; }));
        } else {
            // Desmarcados pela pessoa, continuam assim.
            std::this_thread::sleep_for(Millis{300});
            EXPECT_FALSE(platform.sensing());
        }
    }
}

TEST_F(EngineTest, SensorTomadoPorOutroAplicativoExplicaOMotivoNosDoisLados) {
    connectLan();
    engine->setFeature(Feature::Camera, true);
    ASSERT_TRUE(platform.wait([&] { return platform.plan.has_value(); }));
    engine->interrupted(Feature::Camera, Reason::SensorBusy);
    ASSERT_TRUE(platform.wait([&] {
        return !platform.plan &&
               platform.snapshot.features[index(Feature::Camera)].reason == Reason::SensorBusy;
    }));
    ASSERT_TRUE(host.wait(
        [&] { return host.states[index(Feature::Camera)].reason == Reason::SensorBusy; }));
    // As demais funções seguem, a marca fica e a pessoa pode tentar de novo.
    EXPECT_EQ(platform.now().phase, DevicePhase::Connected);
    EXPECT_TRUE(wanted(Feature::Camera));
    engine->setFeature(Feature::Camera, true);
    EXPECT_TRUE(platform.wait([&] { return platform.plan.has_value(); }));
}

// Perder a vez de tocar para uma música ou uma ligação não é desmarcar o som.
TEST_F(EngineTest, SomTomadoPorOutroAplicativoContinuaMarcadoNosDoisLados) {
    connectLan();
    engine->setFeature(Feature::Playback, true);
    ASSERT_TRUE(platform.wait([&] { return platform.playing; }));
    engine->interrupted(Feature::Playback, Reason::SensorBusy);
    ASSERT_TRUE(platform.wait([&] { return !platform.playing; }));
    ASSERT_TRUE(host.wait([&] {
        const FeatureStatus& playback = host.states[index(Feature::Playback)];
        return playback.state == FeatureState::Off && playback.reason == Reason::SensorBusy;
    }));
    EXPECT_TRUE(host.read([&] { return host.states[index(Feature::Playback)].wanted; }));
    EXPECT_TRUE(wanted(Feature::Playback));
    engine->setForeground(false);
    engine->setForeground(true);
    EXPECT_TRUE(platform.wait([&] { return platform.playing; }));
}

TEST_F(EngineTest, SegundoPlanoFechaTudoEVoltaComoEstava) {
    connectLan();
    configureScreen(1);
    host.run([&] {
        host.session->features().turnOn(Feature::Playback);
        host.session->features().turnOn(Feature::Touch);
    });
    engine->setFeature(Feature::Microphone, true);
    engine->setFeature(Feature::Camera, true);
    ASSERT_TRUE(platform.wait([&] {
        return platform.playing && platform.recording && platform.plan &&
               platform.state(Feature::Touch) == FeatureState::On;
    }));
    engine->setForeground(false);
    ASSERT_TRUE(
        platform.wait([&] { return !platform.playing && !platform.recording && !platform.plan; }));
    ASSERT_TRUE(host.wait([&] {
        return std::ranges::none_of(
            host.states, [](const FeatureStatus& s) { return s.state == FeatureState::On; });
    }));
    // Pausar não é desmarcar.
    for (const Feature feature : kAllFeatures) EXPECT_TRUE(wanted(feature));
    engine->setForeground(true);
    EXPECT_TRUE(platform.wait([&] {
        return platform.state(Feature::Screen) == FeatureState::On && platform.playing &&
               platform.state(Feature::Touch) == FeatureState::On && platform.recording &&
               platform.plan;
    }));
    EXPECT_TRUE(platform.now().approvals.empty());
}

TEST_F(EngineTest, QuedaRetomaSozinhaComoEstava) {
    connectLan();
    for (const bool oldVersion : {false, true}) {
        host.oldVersion = oldVersion;
        for (const Feature f : {Feature::Touch, Feature::Playback, Feature::Microphone}) {
            engine->setFeature(f, true);
        }
        const auto everything = [&] {
            return platform.playing && platform.recording &&
                   platform.state(Feature::Touch) == FeatureState::On;
        };
        ASSERT_TRUE(platform.wait(everything)) << oldVersion;
        platform.change([&] { platform.phases.clear(); });
        host.drop();
        ASSERT_TRUE(platform.wait([&] {
            return std::ranges::find(platform.phases, DevicePhase::Reconnecting) !=
                   platform.phases.end();
        }));
        EXPECT_FALSE(platform.sensing());
        ASSERT_TRUE(
            platform.wait([&] { return platform.snapshot.phase == DevicePhase::Connected; }));
        EXPECT_TRUE(host.wait([&] { return host.resumed; }));
        EXPECT_TRUE(platform.wait(everything)) << oldVersion;
        // O que nunca foi marcado continua desligado.
        EXPECT_FALSE(platform.read([&] { return platform.plan.has_value(); }));
        EXPECT_NE(platform.now().features[index(Feature::Screen)].state, FeatureState::On);
    }
}

// O Android corta a rede de quem sai da frente: até uma ligação curta derruba a sessão.
TEST_F(EngineTest, QuedaEmSegundoPlanoEsperaAPessoaEVoltaComoEstava) {
    connectLan();
    configureScreen(1);
    engine->setFeature(Feature::Playback, true);
    engine->setFeature(Feature::Microphone, true);
    ASSERT_TRUE(platform.wait([&] { return platform.playing && platform.recording; }));
    engine->setForeground(false);
    ASSERT_TRUE(platform.wait([&] { return !platform.playing && !platform.recording; }));
    host.drop();
    ASSERT_TRUE(
        platform.wait([&] { return platform.snapshot.phase == DevicePhase::Reconnecting; }));
    // Com o celular no bolso, ninguém procura o PC. A primeira tentativa sairia em 200 ms.
    std::this_thread::sleep_for(Millis{500});
    EXPECT_EQ(platform.now().phase, DevicePhase::Reconnecting);
    host.run([&] { EXPECT_EQ(host.session, nullptr); });
    engine->setForeground(true);
    ASSERT_TRUE(platform.wait([&] {
        return platform.snapshot.phase == DevicePhase::Connected && platform.playing &&
               platform.recording && platform.state(Feature::Screen) == FeatureState::On;
    }));
    EXPECT_TRUE(host.wait([&] { return host.resumed; }));
}

TEST_F(EngineTest, SessaoEncerradaNoPcDuranteAAusenciaNaoVoltaSozinha) {
    connectLan();
    engine->setForeground(false);
    host.run([&] { host.session->close(Reason::UserRequest); });
    ASSERT_TRUE(platform.wait([&] { return platform.snapshot.phase == DevicePhase::Idle; }));
    engine->setForeground(true);
    std::this_thread::sleep_for(Millis{500});
    EXPECT_EQ(platform.now().phase, DevicePhase::Idle);
}

TEST_F(EngineTest, TelaDesligadaPelaPessoaContinuaDesligadaNaVolta) {
    connectLan();
    configureScreen(1);
    engine->setFeature(Feature::Playback, true);
    engine->setFeature(Feature::Screen, false);
    ASSERT_TRUE(platform.wait(
        [&] { return platform.playing && platform.state(Feature::Screen) == FeatureState::Off; }));
    engine->setForeground(false);
    ASSERT_TRUE(platform.wait([&] { return !platform.playing; }));
    engine->setForeground(true);
    ASSERT_TRUE(platform.wait([&] { return platform.playing; }));
    EXPECT_EQ(platform.now().features[index(Feature::Screen)].state, FeatureState::Off);
}

TEST_F(EngineTest, RetomadaInsisteEnquantoOPcNaoResponde) {
    connectLan();
    const Endpoint address = listener->endpoint();
    listener.reset();
    host.drop();
    ASSERT_TRUE(
        platform.wait([&] { return platform.snapshot.phase == DevicePhase::Reconnecting; }));
    // A primeira tentativa sai depois de 200 ms e não encontra ninguém; a segunda, 600 ms depois.
    std::this_thread::sleep_for(std::chrono::milliseconds(500));
    listen(address);
    ASSERT_TRUE(platform.wait([&] { return platform.snapshot.phase == DevicePhase::Connected; }));
    EXPECT_TRUE(host.wait([&] { return host.resumed; }));
}

// Um computador que dorme fica fora do ar por muito mais tempo do que uma queda.
TEST_F(EngineTest, PcQueDormeEEsperadoSemDesistir) {
    connectLan();
    const Endpoint address = listener->endpoint();
    host.run([&] { host.session->close(Reason::Locked); });
    ASSERT_TRUE(platform.wait([&] { return platform.awaitingUnlock(); }));
    listener.reset();
    host.drop();
    // De uma queda comum, ele desiste depois de cinco tentativas, em 8,5 s.
    std::this_thread::sleep_for(std::chrono::milliseconds(9500));
    EXPECT_TRUE(platform.read([&] { return platform.awaitingUnlock(); }));
    listen(address);
    ASSERT_TRUE(platform.wait([&] { return platform.snapshot.phase == DevicePhase::Connected; }));
    EXPECT_TRUE(host.wait([&] { return host.resumed; }));
}

TEST_F(EngineTest, ConexaoPedidaComOPcBloqueadoEsperaODesbloqueio) {
    connectLan();
    engine->disconnect();
    ASSERT_TRUE(platform.wait([&] { return platform.snapshot.phase == DevicePhase::Idle; }));
    host.locked = true;
    engine->connect(listener->endpoint(), false);
    ASSERT_TRUE(host.wait([&] { return host.refused.size() == 3; }));
    EXPECT_TRUE(platform.wait([&] { return platform.awaitingUnlock(); }));
    // Quem espera pode desistir.
    engine->disconnect();
    ASSERT_TRUE(platform.wait([&] { return platform.snapshot.phase == DevicePhase::Idle; }));
    engine->connect(listener->endpoint(), false);
    ASSERT_TRUE(platform.wait([&] { return platform.awaitingUnlock(); }));
    host.locked = false;
    ASSERT_TRUE(platform.wait([&] { return platform.snapshot.phase == DevicePhase::Connected; }));
    // Não há sessão a retomar: quem pediu esta foi a pessoa, e o PC a aceita como nova.
    host.read([&] { EXPECT_EQ(std::ranges::count(host.refused, true), 0); });
    EXPECT_FALSE(host.read([&] { return host.resumed; }));
}

TEST_F(EngineTest, RetomadaInsisteQuandoAConexaoCaiNaNegociacao) {
    connectLan();
    const Endpoint address = listener->endpoint();
    listener.reset();
    std::promise<void> dropped;
    listener = TcpListener::open(address, {}, [&, first = true](auto channel, const auto&) mutable {
        channel.reset();
        if (std::exchange(first, false)) dropped.set_value();
    });
    host.drop();
    ASSERT_EQ(dropped.get_future().wait_for(std::chrono::seconds(5)), std::future_status::ready);
    listener.reset();
    listen(address);
    ASSERT_TRUE(platform.wait([&] { return platform.snapshot.phase == DevicePhase::Connected; }));
    EXPECT_TRUE(host.wait([&] { return host.resumed; }));
}

TEST_F(EngineTest, EsquecerOPcEncerraASessao) {
    connectLan();
    engine->forget(host.identity.fingerprint());
    ASSERT_TRUE(platform.wait([&] { return platform.snapshot.phase == DevicePhase::Idle; }));
    EXPECT_EQ(platform.now().reason, Reason::Revoked);
    EXPECT_TRUE(engine->trustedHosts().empty());
    ASSERT_TRUE(host.wait([&] { return host.closed.has_value(); }));
    EXPECT_EQ(host.closed, Reason::Revoked);
}

TEST_F(EngineTest, EsquecerOPcDuranteAQuedaCancelaARetomada) {
    connectLan();
    listener.reset();
    host.drop();
    ASSERT_TRUE(
        platform.wait([&] { return platform.snapshot.phase == DevicePhase::Reconnecting; }));
    engine->forget(host.identity.fingerprint());
    ASSERT_TRUE(platform.wait([&] { return platform.snapshot.phase == DevicePhase::Idle; }));
    EXPECT_EQ(platform.now().reason, Reason::Revoked);
    // Nenhuma tentativa agendada antes disso pode voltar a procurar o PC.
    std::this_thread::sleep_for(std::chrono::milliseconds(900));
    EXPECT_TRUE(platform.wait([&] { return platform.phases.back() == DevicePhase::Idle; }));
    EXPECT_EQ(platform.now().reason, Reason::Revoked);
}

// Sem insistir, ele sumiria da lista do PC até a pessoa reabrir o aplicativo.
TEST_F(EngineTest, QuedaDuranteOAvisoNaoFazOAparelhoDesistirDoPc) {
    connectLan();
    engine->disconnect();
    const Endpoint address = listener->endpoint();
    listener.reset();
    std::promise<void> dropped;
    listener = TcpListener::open(address, {}, [&, first = true](auto channel, const auto&) mutable {
        channel.reset();
        if (std::exchange(first, false)) dropped.set_value();
    });
    engine->standBy({{host.identity.fingerprint(), address}});
    ASSERT_EQ(dropped.get_future().wait_for(std::chrono::seconds(5)), std::future_status::ready);
    listener.reset();
    listen(address);
    ASSERT_TRUE(host.wait([&] { return host.nearby == 1; }));
    EXPECT_EQ(platform.now().phase, DevicePhase::Idle);
    host.called = true;
    EXPECT_TRUE(platform.wait([&] { return platform.snapshot.phase == DevicePhase::Connected; }));
}

TEST_F(EngineTest, SoAvisaAosPcsPareados) {
    connectLan();
    engine->disconnect();
    std::atomic<int> contacts = 0;
    const auto stranger =
        TcpListener::open({"127.0.0.1", 0}, {}, [&](auto, const auto&) { ++contacts; });
    const Fingerprint pc = host.identity.fingerprint();
    engine->standBy(
        {{Identity::create()->fingerprint(), stranger->endpoint()}, {pc, listener->endpoint()}});
    ASSERT_TRUE(host.wait([&] { return host.nearby == 1; }));
    // Esquecido pela pessoa, o PC o perde de vista na hora.
    engine->forget(pc);
    EXPECT_TRUE(host.wait([&] { return host.nearby == 0; }));
    EXPECT_EQ(contacts, 0);
}

TEST_F(EngineTest, ToqueChegaNormalizadoEECanceladoAoGirar) {
    connectLan();
    configureScreen(4);
    host.run([&] { host.session->features().turnOn(Feature::Touch); });
    ASSERT_TRUE(platform.wait([&] { return platform.state(Feature::Touch) == FeatureState::On; }));
    engine->touch({{7, TouchPhase::Down, {1000, 600}}});
    ASSERT_TRUE(host.wait([&] { return host.touches.size() == 1; }));
    EXPECT_EQ(host.touches[0].layout, 4U);
    EXPECT_NEAR(host.touches[0].contacts[0].x / 65535.0, 0.5, 0.001);
    EXPECT_NEAR(host.touches[0].contacts[0].y / 65535.0, 0.5, 0.001);
    engine->setView({1200, 2000});
    ASSERT_TRUE(host.wait([&] { return host.touches.size() == 2; }));
    EXPECT_EQ(host.touches[1].contacts[0].phase, TouchPhase::Cancel);
}

TEST_F(EngineTest, NomeDoPcAnteriorNaoApareceEmOutraConexao) {
    connectLan();
    engine->disconnect();
    ASSERT_TRUE(platform.wait([&] { return platform.snapshot.phase == DevicePhase::Idle; }));
    host.authority.reply = std::nullopt;
    engine->connect(Invite{listener->endpoint(), host.window.open(), host.identity.fingerprint()});
    ASSERT_TRUE(
        platform.wait([&] { return platform.snapshot.phase == DevicePhase::AwaitingHost; }));
    EXPECT_EQ(platform.now().hostName, "");
}

TEST_F(EngineTest, DestruirDuranteTentativaNaoTrava) {
    host.authority.reply = std::nullopt;
    engine->connect(Invite{listener->endpoint(), host.window.open(), host.identity.fingerprint()});
    ASSERT_TRUE(
        platform.wait([&] { return platform.snapshot.phase == DevicePhase::AwaitingHost; }));
    const auto before = SteadyClock::instance().now();
    engine.reset();
    EXPECT_LT(SteadyClock::instance().now() - before, Micros{3'000'000});
}

// O mesmo arquivo é lido pelos testes do aplicativo Android: um nome trocado de um lado só falha
// aqui ou lá.
TEST(DeviceContract, RetratoENomesCombinamComOAplicativo) {
    std::ifstream file(MD_FIXTURES "/device-state.json");
#ifdef _WIN32
    // Num Windows de verdade, os testes chegam prontos, sem os arquivos do projeto.
    if (!file) GTEST_SKIP() << "sem o contrato";
#endif
    const auto contract = nlohmann::json::parse(file);

    DeviceSnapshot snapshot;
    snapshot.phase = DevicePhase::Connected;
    snapshot.route = RouteKind::Usb;
    snapshot.hostName = "Mesa da sala é aqui";
    snapshot.hostId = "00ff00ff";
    snapshot.hostAddress = "192.168.0.10:47800";
    snapshot.pairingCode = "012345";
    snapshot.reason = Reason::LinkLost;
    snapshot.features = {{{FeatureState::On, Reason::None, 3, true},
                          {FeatureState::Requested, Reason::None, 0, true},
                          {FeatureState::Off, Reason::Background, 1, true},
                          {FeatureState::Off, Reason::PermissionDenied, 0, false},
                          {FeatureState::Unavailable, Reason::Unsupported, 0, false}}};
    snapshot.approvals = {Feature::Microphone, Feature::Camera};
    snapshot.host.speakersName = "Tablet";
    snapshot.host.microphoneName = "MultiDisplay Microphone";
    snapshot.host.cameraName = "MultiDisplay Camera";
    snapshot.screen = {.display = {1920, 1200}, .video = {1920, 1200}, .fps = 60};
    snapshot.quality.video = {1280, 800};
    snapshot.quality.fps = 30;
    snapshot.quality.bitrate = 4'000'000;
    snapshot.quality.cause = Reason::Congestion;
    snapshot.camera = {.front = false, .maxHeight = 1080};
    snapshot.profile = QualityProfile::Reading;
    snapshot.latencyMs = 42.5;
    snapshot.rttMs = 3.25;
    EXPECT_EQ(nlohmann::json::parse(toJson(snapshot)), contract["state"]);

    const auto check = [&](const char* list, auto last) {
        std::vector<std::string> names;
        for (int value = 0; value <= static_cast<int>(last); ++value) {
            names.emplace_back(toString(static_cast<decltype(last)>(value)));
        }
        EXPECT_EQ(names, contract[list].get<std::vector<std::string>>());
    };
    check("phases", DevicePhase::Reconnecting);
    check("features", Feature::Camera);
    check("feature_states", FeatureState::On);
    check("profiles", QualityProfile::Fluidity);
    check("reasons", Reason::Internal);
}
