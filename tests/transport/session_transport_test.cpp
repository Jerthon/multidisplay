// Sessões completas sobre os transportes reais: o mesmo conjunto de testes vale para cabo e rede.
#include <atomic>
#include <chrono>
#include <future>
#include <map>
#include <optional>
#include <random>

#include "link_fixture.hpp"
#include "md/core/session.hpp"
#include "md/media/h264.hpp"
#include "md/transport/cable_transport.hpp"
#include "md/transport/event_gate.hpp"
#include "md/transport/webrtc_transport.hpp"

using namespace md;
using namespace md::test;

namespace {

// Guarda o que chegou, com espera por condição.
struct Recorder final : SessionObserver {
    void onSessionMessage(const msg::SessionMessage&) override {
        note([&] { ++messages; });
    }
    void onFeatureChanged(Feature f, FeatureStatus s) override {
        note([&] { states[f] = s; });
    }
    void onApprovalNeeded(Feature f) override {
        note([&] { asked.push_back(f); });
    }
    void onSuspended() override {}
    void onResumed() override {}
    void onSessionClosed(Reason r) override {
        note([&] { closed = r; });
    }
    void onTouchData(BytesView) override {
        note([&] { ++touches; });
    }
    void onMedia(Message&& m) override {
        note([&] { media.push_back(std::move(m)); });
    }
    void onKeyframeNeeded(StreamId) override {
        note([&] { ++keyframes; });
    }

    template <class F>
    void note(F&& change) {
        const std::lock_guard lock(mutex);
        change();
        wake.notify_all();
    }
    template <class F>
    bool wait(F&& ready) {
        std::unique_lock lock(mutex);
        return wake.wait_for(lock, Millis{30'000}, std::forward<F>(ready));
    }

    std::mutex mutex;
    std::condition_variable wake;
    int messages = 0;
    int touches = 0;
    int keyframes = 0;
    std::map<Feature, FeatureStatus> states;
    std::vector<Feature> asked;
    std::vector<Message> media;
    std::optional<Reason> closed;
};

// Um lado da sessão com executor próprio, como nos programas de verdade.
class Side {
  public:
    explicit Side(const char* name) : executor(name) {}
    ~Side() {
        run([this] { session.reset(); });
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
    Recorder events;
    ThreadExecutor executor;
    std::optional<Session> session;
};

class SessionOverTransport : public LinkTest, public testing::WithParamInterface<RouteKind> {
  protected:
    void SetUp() override {
        hostSide.trusted.insert(device.fingerprint());
        deviceSide.trusted.insert(host.fingerprint());
        auto [pcLink, phoneLink] = connect({"Tablet", {}, host.fingerprint(), false});
        ASSERT_TRUE(pcLink.link && phoneLink.link);
        std::unique_ptr<Transport> a;
        std::unique_ptr<Transport> b;
        if (GetParam() == RouteKind::Usb) {
            auto entering = std::async(std::launch::async,
                                       [&] { return enterCable(*pcLink.link, Role::Host); });
            ASSERT_EQ(enterCable(*phoneLink.link, Role::Device), Reason::None);
            ASSERT_EQ(entering.get(), Reason::None);
            auto [hostTls, hostRest] = pcLink.link->release();
            auto [deviceTls, deviceRest] = phoneLink.link->release();
            a = std::make_unique<CableTransport>(std::move(hostTls), std::move(hostRest));
            b = std::make_unique<CableTransport>(std::move(deviceTls), std::move(deviceRest));
        } else {
            a = std::make_unique<WebRtcTransport>(std::move(pcLink.link),
                                                  LanRoute{Role::Host, "127.0.0.1", "127.0.0.1"});
            b = std::make_unique<WebRtcTransport>(std::move(phoneLink.link),
                                                  LanRoute{Role::Device, "127.0.0.1", "127.0.0.1"});
        }
        pc.run([&] {
            pc.session.emplace(Role::Host, pc.executor, std::move(a), pc.events);
            for (const Feature f : {Feature::Screen, Feature::Touch, Feature::Playback}) {
                pc.session->features().setAvailable(f, true);
            }
            pc.session->start(msg::HostCapabilities{});
        });
        phone.run([&] {
            phone.session.emplace(Role::Device, phone.executor, std::move(b), phone.events);
            phone.session->features().setAvailable(Feature::Microphone, true);
            phone.session->features().setAvailable(Feature::Camera, true);
            msg::DeviceCapabilities capabilities;
            capabilities.panel = {1920, 1200};
            capabilities.decoder = {{1920, 1088}, 60, true};
            capabilities.encoder = {{1280, 720}, 30, true};
            phone.session->start(capabilities);
        });
        ASSERT_TRUE(pc.events.wait([&] { return pc.events.messages > 0; }));
        ASSERT_TRUE(phone.events.wait([&] { return phone.events.messages > 0; }));
        // Espera cada lado conhecer as funções que o outro oferece.
        ASSERT_TRUE(pc.events.wait([&] { return on(pc, Feature::Camera, FeatureState::Off); }));
        ASSERT_TRUE(
            phone.events.wait([&] { return on(phone, Feature::Touch, FeatureState::Off); }));
    }

    static bool on(Side& side, Feature feature, FeatureState state) {
        const auto it = side.events.states.find(feature);
        return it != side.events.states.end() && it->second.state == state;
    }
    // Liga uma função e espera os dois lados concordarem.
    std::uint32_t enable(Feature feature) {
        Side& owner = ownerOf(feature) == Role::Host ? pc : phone;
        Side& other = ownerOf(feature) == Role::Host ? phone : pc;
        owner.run([&] { owner.session->features().turnOn(feature); });
        EXPECT_TRUE(other.events.wait([&] { return on(other, feature, FeatureState::On); }));
        const std::lock_guard lock(other.events.mutex);
        return other.events.states[feature].epoch;
    }
    // Verdadeiro quando tudo o que foi aceito chegou ou foi descartado de propósito, por ter
    // envelhecido na fila em uma máquina parada por instantes. A lacuna na numeração denuncia o
    // descarte assim que chega a mensagem seguinte do mesmo fluxo.
    static bool accountedFor(Side& from, Side& to, std::size_t accepted, const Message& sound,
                             const Message& image) {
        const auto complete = [&] {
            const auto lost = [&](const Message& m) {
                return to.session->transport().received(m.stream).lost;
            };
            // Uma trava por vez: o transporte entrega cada mensagem segurando a dele.
            const std::size_t missed = lost(sound) + lost(image);
            const std::lock_guard lock(to.events.mutex);
            return to.events.media.size() + missed >= accepted;
        };
        for (int round = 0; round < 10; ++round) {
            for (int i = 0; i < 100; ++i) {
                if (complete()) return true;
                std::this_thread::sleep_for(Millis{10});
            }
            for (const Message& next : {sound, image}) {
                accepted += from.session->sendMedia(Message(next)) ? 1 : 0;
            }
        }
        const auto lost = [&](const Message& m) {
            return to.session->transport().received(m.stream).lost;
        };
        const std::size_t lostSound = lost(sound);
        const std::size_t lostImage = lost(image);
        const std::lock_guard lock(to.events.mutex);
        ADD_FAILURE() << accepted << " aceitas, " << to.events.media.size() << " entregues, "
                      << lostSound << " de som e " << lostImage << " de vídeo perdidas";
        return false;
    }
    // Como o codificador real, pula o quadro enquanto a fila não escoa: em uma máquina lenta, o
    // que envelhece nela é descartado sem deixar lacuna.
    static std::size_t offer(Side& from, Message&& image) {
        if (from.session->transport().backlog(image.stream) > Micros{50'000}) return 0;
        return from.session->sendMedia(std::move(image)) ? 1 : 0;
    }
    static Message video(StreamId stream, std::uint32_t generation, std::size_t size, bool keyframe,
                         std::mt19937& random) {
        Message m;
        m.stream = stream;
        m.generation = generation;
        m.captureUs = static_cast<std::uint64_t>(SteadyClock::instance().now().count());
        m.keyframe = keyframe;
        const auto nal = [&](std::uint8_t header, std::size_t length) {
            Bytes body{header};
            while (body.size() < length) {
                body.push_back(static_cast<std::uint8_t>(random() % 250 + 2));
            }
            h264::appendNal(m.payload, body);
        };
        if (keyframe) {
            nal(0x67, 20);
            nal(0x68, 6);
        }
        nal(keyframe ? 0x65 : 0x41, size);
        return m;
    }

    std::mt19937 random_{9};
    Side pc{"pc"};
    Side phone{"aparelho"};
};

} // namespace

TEST_P(SessionOverTransport, TelaChegaIntactaEEmOrdem) {
    enable(Feature::Screen);
    pc.session->setScreenGeneration(5);
    phone.session->setScreenGeneration(5);
    std::mt19937 random(1);
    std::vector<Bytes> sent;
    for (int i = 0; i < 90; ++i) {
        Message m = video(StreamId::Screen, 5, i == 0 ? 120'000 : 40'000, i == 0, random);
        sent.push_back(m.payload);
        // Como o codificador real, espera a fila escoar: a máquina de teste pode estar ocupada.
        while (pc.session->transport().backlog(StreamId::Screen) > Micros{50'000}) {
            std::this_thread::sleep_for(Millis{2});
        }
        ASSERT_TRUE(pc.session->sendMedia(std::move(m)));
        std::this_thread::sleep_for(Millis{8});
    }
    ASSERT_TRUE(phone.events.wait([&] { return phone.events.media.size() == sent.size(); }));
    for (std::size_t i = 0; i < sent.size(); ++i) {
        ASSERT_EQ(phone.events.media[i].payload, sent[i]) << i;
    }
    EXPECT_TRUE(phone.events.media[0].keyframe);
    EXPECT_EQ(phone.session->transport().received(StreamId::Screen).lost, 0U);
}

TEST_P(SessionOverTransport, TodosOsFluxosAoMesmoTempo) {
    enable(Feature::Screen);
    enable(Feature::Touch);
    const std::uint32_t playback = enable(Feature::Playback);
    const std::uint32_t microphone = enable(Feature::Microphone);
    const std::uint32_t camera = enable(Feature::Camera);
    pc.session->setScreenGeneration(1);
    phone.session->setScreenGeneration(1);

    const auto audio = [](StreamId stream, std::uint32_t epoch) {
        Message m;
        m.stream = stream;
        m.generation = epoch;
        m.captureUs = 1;
        m.payload = Bytes(160, 0x42);
        return m;
    };
    std::mt19937 a(1);
    std::mt19937 b(2);
    // Conta só o que o transporte aceitou: sob pressão ele descarta de propósito.
    std::size_t toPc = 0;
    std::size_t toPhone = 0;
    std::thread phoneSends([&] {
        for (int i = 0; i < 100; ++i) {
            toPc += phone.session->sendMedia(audio(StreamId::Microphone, microphone)) ? 1 : 0;
            if (i % 3 == 0)
                toPc += offer(phone, video(StreamId::Camera, camera, 15'000, i == 0, b));
            TouchFrame frame;
            frame.sequence = static_cast<std::uint32_t>(i);
            phone.session->sendTouch(frame);
            std::this_thread::sleep_for(Millis{10});
        }
    });
    for (int i = 0; i < 100; ++i) {
        toPhone += pc.session->sendMedia(audio(StreamId::Playback, playback)) ? 1 : 0;
        if (i % 2 == 0) toPhone += offer(pc, video(StreamId::Screen, 1, 50'000, i == 0, a));
        std::this_thread::sleep_for(Millis{10});
    }
    phoneSends.join();
    EXPECT_GT(toPhone, 100U);
    EXPECT_GT(toPc, 100U);
    EXPECT_TRUE(accountedFor(pc, phone, toPhone, audio(StreamId::Playback, playback),
                             video(StreamId::Screen, 1, 100, true, a)));
    EXPECT_TRUE(accountedFor(phone, pc, toPc, audio(StreamId::Microphone, microphone),
                             video(StreamId::Camera, camera, 100, true, b)));
    EXPECT_TRUE(pc.events.wait([&] { return pc.events.touches >= 90; }));
}

TEST_P(SessionOverTransport, SensorDesligadoNaoDeixaPassarNada) {
    const std::uint32_t epoch = enable(Feature::Microphone);
    Message m;
    m.stream = StreamId::Microphone;
    m.generation = epoch;
    m.payload = {1};
    ASSERT_TRUE(phone.session->sendMedia(Message(m)));
    ASSERT_TRUE(pc.events.wait([&] { return pc.events.media.size() == 1; }));
    phone.run([&] { phone.session->features().turnOff(Feature::Microphone, Reason::UserRequest); });
    ASSERT_TRUE(pc.events.wait([&] { return on(pc, Feature::Microphone, FeatureState::Off); }));
    EXPECT_FALSE(phone.session->sendMedia(Message(m)));
    EXPECT_FALSE(phone.session->sendMedia(video(StreamId::Camera, 1, 100, true, random_)));
    // Religar muda a época: um pacote antigo que ainda circule é recusado.
    const std::uint32_t second = enable(Feature::Microphone);
    EXPECT_NE(second, epoch);
    EXPECT_FALSE(phone.session->sendMedia(Message(m)));
}

TEST_P(SessionOverTransport, EncerrarAvisaOOutroLado) {
    pc.run([&] { pc.session->close(Reason::UserRequest); });
    pc.run([&] { pc.session.reset(); });
    ASSERT_TRUE(phone.events.wait([&] { return phone.events.closed.has_value(); }));
    EXPECT_EQ(phone.events.closed, Reason::UserRequest);
}

TEST_P(SessionOverTransport, QuedaRepentinaEPercebida) {
    pc.run([&] { pc.session.reset(); });
    ASSERT_TRUE(phone.events.wait([&] { return phone.events.closed.has_value(); }));
}

TEST_P(SessionOverTransport, DestruirDuranteTrafegoNaoTrava) {
    enable(Feature::Screen);
    pc.session->setScreenGeneration(1);
    phone.session->setScreenGeneration(1);
    std::atomic<bool> stop{false};
    std::mt19937 random(1);
    std::thread sender([&] {
        for (int i = 0; !stop; ++i) {
            pc.session->sendMedia(video(StreamId::Screen, 1, 30'000, i % 10 == 0, random));
        }
    });
    std::this_thread::sleep_for(Millis{200});
    phone.run([&] { phone.session.reset(); });
    stop = true;
    sender.join();
}

// Canal em que cada envio leva um tempo, como uma transferência USB, e se perde se o canal fechar
// antes do fim.
class SlowChannel final : public ByteChannel {
  public:
    SlowChannel(std::unique_ptr<ByteChannel> inner, std::atomic<bool>& busy)
        : inner_(std::move(inner)), busy_(busy) {}
    std::size_t read(std::span<std::uint8_t> out) override { return inner_->read(out); }
    bool write(BytesView data) override {
        busy_ = true;
        std::this_thread::sleep_for(Millis{50});
        const bool sent = inner_->write(data);
        busy_ = false;
        return sent;
    }
    void setReadDeadline(std::optional<Micros> deadline) override {
        inner_->setReadDeadline(deadline);
    }
    void close() override { inner_->close(); }
    [[nodiscard]] bool closed() const override { return inner_->closed(); }

  private:
    std::unique_ptr<ByteChannel> inner_;
    std::atomic<bool>& busy_;
};

// Guarda a última mensagem de controle; o resto não interessa aqui.
struct ControlListener final : TransportListener {
    void onTransportReady() override {}
    void onControl(BytesView data) override { heard.set_value(Bytes(data.begin(), data.end())); }
    void onFeedback(BytesView) override {}
    void onTouch(BytesView) override {}
    void onMedia(Message&&) override {}
    void onKeyframeNeeded(StreamId) override {}
    void onTransportClosed(Reason) override {}
    std::promise<Bytes> heard;
};

TEST(CableTransport, FecharEsperaOEnvioEmCurso) {
    const Identity pcIdentity = *Identity::create();
    const Identity phoneIdentity = *Identity::create();
    auto [pcEnd, phoneEnd] = channelPair();
    std::atomic<bool> busy{false};
    auto answering = std::async(std::launch::async, [&, end = std::move(phoneEnd)]() mutable {
        return SecureLink::negotiate(std::move(end), phoneIdentity, SecureLink::Side::Client,
                                     Micros{5'000'000});
    });
    auto pcLink = SecureLink::negotiate(std::make_unique<SlowChannel>(std::move(pcEnd), busy),
                                        pcIdentity, SecureLink::Side::Server, Micros{5'000'000});
    auto phoneLink = answering.get();
    ASSERT_TRUE(pcLink && phoneLink);

    ControlListener pcEvents;
    ControlListener phoneEvents;
    CableTransport phone(std::move(phoneLink), {});
    CableTransport pc(std::move(pcLink), {});
    phone.start(phoneEvents);
    pc.start(pcEvents);
    const Bytes farewell{1, 2, 3};
    ASSERT_TRUE(pc.sendControl(farewell));
    // Neste ponto a fila já está vazia, mas a mensagem ainda não saiu do computador.
    while (!busy) std::this_thread::yield();
    pc.close();

    auto heard = phoneEvents.heard.get_future();
    ASSERT_EQ(heard.wait_for(std::chrono::seconds(2)), std::future_status::ready);
    EXPECT_EQ(heard.get(), farewell);
}

// A biblioteca de rede chama de volta durante o fim e até depois dele.
TEST(Gate, FecharEsperaQuemEntrouENinguemPassaDepois) {
    int events = 0;
    Gate<int> gate;
    gate.open(events);
    std::promise<void> entered;
    std::promise<void> leave;
    std::promise<void> closed;
    std::thread library([&] {
        gate.deliver([&](int& count) {
            entered.set_value();
            leave.get_future().wait();
            ++count;
        });
        closed.get_future().wait();
        gate.deliver([](int& count) { ++count; });
    });
    entered.get_future().wait();
    auto closing = std::async(std::launch::async, [&] { gate.close(); });
    EXPECT_EQ(closing.wait_for(Millis{50}), std::future_status::timeout);
    leave.set_value();
    closing.get();
    EXPECT_EQ(events, 1);
    closed.set_value();
    library.join();
    EXPECT_EQ(events, 1);
}

INSTANTIATE_TEST_SUITE_P(Rotas, SessionOverTransport,
                         testing::Values(RouteKind::Usb, RouteKind::Lan),
                         [](const auto& route) { return std::string(toString(route.param)); });
