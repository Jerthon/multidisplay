// Sessão completa entre dois lados com relógio manual: capacidades, mídia, silêncio e despedida.
#include <optional>
#include <vector>

#include <gtest/gtest.h>

#include "fake_transport.hpp"
#include "md/core/session.hpp"

using namespace md;
using md::test::FakeLink;
using md::test::FakeTransport;

namespace {

struct Recorder final : SessionObserver {
    void onSessionMessage(const msg::SessionMessage& m) override { messages.push_back(m); }
    void onFeatureChanged(Feature, FeatureStatus) override {}
    void onApprovalNeeded(Feature f) override { asked.push_back(f); }
    void onSuspended() override { ++suspended; }
    void onResumed() override { ++resumed; }
    void onSessionClosed(Reason r) override { closed.push_back(r); }
    void onTouchData(BytesView) override { ++touches; }
    void onMedia(Message&& m) override { media.push_back(std::move(m)); }
    void onKeyframeNeeded(StreamId) override {}

    std::vector<msg::SessionMessage> messages;
    std::vector<Feature> asked;
    std::vector<Reason> closed;
    std::vector<Message> media;
    int suspended = 0;
    int resumed = 0;
    int touches = 0;
};

class SessionTest : public testing::Test {
  protected:
    SessionTest() {
        auto [a, b] = FakeTransport::makePair(executor, link);
        hostTransport = a.get();
        deviceTransport = b.get();
        host.emplace(Role::Host, executor, std::move(a), hostSide);
        device.emplace(Role::Device, executor, std::move(b), deviceSide);
        for (const Feature f : {Feature::Screen, Feature::Touch, Feature::Playback}) {
            host->features().setAvailable(f, true);
        }
        device->features().setAvailable(Feature::Microphone, true);
        device->features().setAvailable(Feature::Camera, true);
        host->start(msg::HostCapabilities{});
        msg::DeviceCapabilities capabilities;
        capabilities.panel = {1920, 1200};
        capabilities.decoder = {{1920, 1088}, 60, true};
        capabilities.encoder = {{1280, 720}, 30, true};
        device->start(capabilities);
        executor.advance(Micros{50'000});
    }

    static Message media(StreamId stream, std::uint32_t generation) {
        Message m;
        m.stream = stream;
        m.generation = generation;
        m.payload = {1, 2, 3};
        return m;
    }

    ManualExecutor executor;
    std::shared_ptr<FakeLink> link = std::make_shared<FakeLink>();
    Recorder hostSide;
    Recorder deviceSide;
    FakeTransport* hostTransport = nullptr;
    FakeTransport* deviceTransport = nullptr;
    std::optional<Session> host;
    std::optional<Session> device;
};

} // namespace

TEST_F(SessionTest, TrocaCapacidadesEFicaAtiva) {
    EXPECT_EQ(host->state(), SessionState::Active);
    EXPECT_EQ(device->state(), SessionState::Active);
    ASSERT_FALSE(hostSide.messages.empty());
    EXPECT_TRUE(std::holds_alternative<msg::DeviceCapabilities>(hostSide.messages[0]));
}

TEST_F(SessionTest, DisponibilidadeDefinidaAntesDaConexaoChegaAoPar) {
    EXPECT_EQ(host->features().status(Feature::Camera).state, FeatureState::Off);
    EXPECT_EQ(device->features().status(Feature::Touch).state, FeatureState::Off);
}

TEST_F(SessionTest, MidiaSoPassaComRecursoLigadoENaEpocaCerta) {
    EXPECT_FALSE(device->sendMedia(media(StreamId::Microphone, 1)));
    device->features().turnOn(Feature::Microphone);
    executor.advance(Micros{10'000});
    const auto epoch = *device->features().openEpoch(Feature::Microphone);
    EXPECT_TRUE(device->sendMedia(media(StreamId::Microphone, epoch)));
    EXPECT_FALSE(device->sendMedia(media(StreamId::Microphone, epoch + 1)));
    executor.advance(Micros{10'000});
    ASSERT_EQ(hostSide.media.size(), 1U);
}

TEST_F(SessionTest, CadaLadoSoEnviaOQueProduz) {
    host->features().turnOn(Feature::Playback);
    device->features().turnOn(Feature::Microphone);
    executor.advance(Micros{10'000});
    EXPECT_FALSE(device->sendMedia(media(StreamId::Playback, 1)));
    EXPECT_FALSE(host->sendMedia(media(StreamId::Microphone, 1)));
    // Um par adulterado que force o envio é barrado também na chegada.
    deviceTransport->sendMedia(media(StreamId::Playback, 1));
    executor.advance(Micros{10'000});
    EXPECT_TRUE(hostSide.media.empty());
}

TEST_F(SessionTest, MidiaEmTransitoNaoEEntregueDepoisDeDesligar) {
    device->features().turnOn(Feature::Camera);
    executor.advance(Micros{10'000});
    link->latency = Micros{50'000};
    device->sendMedia(media(StreamId::Camera, *device->features().openEpoch(Feature::Camera)));
    host->features().turnOff(Feature::Camera);
    executor.advance(Micros{200'000});
    EXPECT_TRUE(hostSide.media.empty());
    // O produtor também limpou a fila de saída dele.
    EXPECT_NE(std::ranges::find(deviceTransport->discarded, StreamId::Camera),
              deviceTransport->discarded.end());
}

TEST_F(SessionTest, TelaExigeAGeracaoConfigurada) {
    host->features().turnOn(Feature::Screen);
    executor.advance(Micros{10'000});
    host->setScreenGeneration(5);
    EXPECT_FALSE(host->sendMedia(media(StreamId::Screen, 4)));
    EXPECT_TRUE(host->sendMedia(media(StreamId::Screen, 5)));
    executor.advance(Micros{10'000});
    EXPECT_TRUE(deviceSide.media.empty()); // o aparelho ainda não configurou a geração 5
    device->setScreenGeneration(5);
    host->sendMedia(media(StreamId::Screen, 5));
    executor.advance(Micros{10'000});
    EXPECT_EQ(deviceSide.media.size(), 1U);
}

TEST_F(SessionTest, SilencioSuspendeEmMenosDeUmSegundoEDesligaSensores) {
    device->features().turnOn(Feature::Microphone);
    host->features().turnOn(Feature::Playback);
    executor.advance(Micros{300'000});
    link->cut = true;
    executor.advance(Micros{1'000'000});
    EXPECT_EQ(hostSide.suspended, 1);
    EXPECT_EQ(deviceSide.suspended, 1);
    EXPECT_FALSE(device->features().isOn(Feature::Microphone));
    EXPECT_FALSE(host->features().isOn(Feature::Microphone));

    link->cut = false;
    executor.advance(Micros{500'000});
    EXPECT_EQ(deviceSide.resumed, 1);
    EXPECT_EQ(device->state(), SessionState::Active);
    // O som nem chegou a desligar. O microfone fica marcado, e quem usa a sessão decide religá-lo.
    EXPECT_TRUE(host->features().isOn(Feature::Playback));
    EXPECT_FALSE(device->features().isOn(Feature::Microphone));
    EXPECT_TRUE(device->features().status(Feature::Microphone).wanted);
    EXPECT_TRUE(host->features().status(Feature::Microphone).wanted);
}

TEST_F(SessionTest, EncerrarAConexaoNaoDesmarcaNada) {
    device->features().turnOn(Feature::Microphone);
    host->features().turnOn(Feature::Touch);
    executor.advance(Micros{100'000});
    host->close(Reason::UserRequest);
    executor.advance(Micros{100'000});
    for (Session* side : {&*host, &*device}) {
        for (const Feature feature : {Feature::Microphone, Feature::Touch}) {
            EXPECT_FALSE(side->features().isOn(feature));
            EXPECT_TRUE(side->features().status(feature).wanted);
        }
    }
}

TEST_F(SessionTest, SemRetornoEncerraPorPerdaDeEnlace) {
    link->cut = true;
    executor.advance(Micros{5'000'000});
    EXPECT_TRUE(hostSide.closed.empty());
    executor.advance(Micros{2'000'000});
    EXPECT_EQ(hostSide.closed, std::vector{Reason::LinkLost});
    EXPECT_EQ(deviceSide.closed, std::vector{Reason::LinkLost});
}

TEST_F(SessionTest, EncerrarAvisaOParUmaUnicaVez) {
    device->close(Reason::UserRequest);
    device->close(Reason::Internal);
    executor.advance(Micros{100'000});
    EXPECT_EQ(deviceSide.closed, std::vector{Reason::UserRequest});
    EXPECT_EQ(hostSide.closed, std::vector{Reason::UserRequest});
}

TEST_F(SessionTest, ControleInvalidoEncerraASessao) {
    const Bytes garbage{'{', 'x'};
    deviceTransport->sendControl(garbage);
    executor.advance(Micros{100'000});
    EXPECT_EQ(hostSide.closed, std::vector{Reason::ProtocolError});
}

TEST_F(SessionTest, ComandoForaDaFilaDeComandosEncerraASessao) {
    // Pela via dos relatórios, um pedido poderia ultrapassar outro ou se repetir.
    deviceTransport->sendFeedback(
        msg::encode(msg::SessionMessage(msg::FeatureRequest{Feature::Playback, true})));
    executor.advance(Micros{100'000});
    EXPECT_EQ(hostSide.closed, std::vector{Reason::ProtocolError});
}

TEST_F(SessionTest, ComandosParadosNaoParecemRedeCaida) {
    // Com perda, a fila de comandos espera a retransmissão; os sinais de vida, não.
    link->controlStuck = true;
    executor.advance(Micros{3'000'000});
    EXPECT_EQ(hostSide.suspended, 0);
    EXPECT_EQ(deviceSide.suspended, 0);
}

TEST_F(SessionTest, TravamentoDesteLadoNaoContaComoSilencioDoOutro) {
    device->features().turnOn(Feature::Microphone);
    executor.advance(Micros{300'000});
    executor.stall(Micros{2'000'000});
    executor.advance(Micros{300'000});
    EXPECT_EQ(hostSide.suspended, 0);
    EXPECT_EQ(deviceSide.suspended, 0);
    EXPECT_TRUE(host->features().isOn(Feature::Microphone));
}

TEST_F(SessionTest, SilencioDepoisDeUmTravamentoAindaSuspende) {
    link->cut = true;
    executor.stall(Micros{2'000'000});
    executor.advance(Micros{1'000'000});
    EXPECT_EQ(hostSide.suspended, 1);
}

// O Android congela o aplicativo fora da frente. Na volta, o PC já encerrou, e esperar por ele
// deixaria a pessoa alguns segundos sem imagem.
TEST_F(SessionTest, TravamentoMaisLongoQueAEsperaDoParEncerraNaHora) {
    link->cut = true;
    executor.stall(Micros{10'000'000});
    executor.advance(Micros{100'000});
    EXPECT_EQ(deviceSide.closed, std::vector{Reason::LinkLost});
}

TEST_F(SessionTest, MetadeDosSinaisPerdidosNaoSuspende) {
    link->feedbackEvery = 2;
    executor.advance(Micros{10'000'000});
    EXPECT_EQ(hostSide.suspended, 0);
    EXPECT_EQ(deviceSide.suspended, 0);
}

TEST_F(SessionTest, ToqueSoChegaComAutorizacaoDoPc) {
    const TouchFrame frame{1, 1, 0, {{0, TouchPhase::Down, 1, 0, 0}}};
    EXPECT_FALSE(device->sendTouch(frame));
    deviceTransport->sendTouch(encodeTouch(frame), false);
    executor.advance(Micros{10'000});
    EXPECT_EQ(hostSide.touches, 0);

    device->features().turnOn(Feature::Touch);
    executor.advance(Micros{10'000});
    EXPECT_EQ(hostSide.asked, std::vector{Feature::Touch});
    host->features().resolveApproval(Feature::Touch, true);
    executor.advance(Micros{10'000});
    EXPECT_TRUE(device->sendTouch(frame));
    executor.advance(Micros{10'000});
    EXPECT_EQ(hostSide.touches, 1);
}

TEST_F(SessionTest, AlinhaRelogiosPelaProvaDeVida) {
    executor.advance(Micros{2'000'000});
    const auto now = executor.clock().now();
    const auto local = host->toLocalTime(static_cast<std::uint64_t>(now.count()));
    ASSERT_TRUE(local);
    EXPECT_NEAR(static_cast<double>(local->count()), static_cast<double>(now.count()), 50.0);
}

TEST_F(SessionTest, DestruirASessaoInvalidaTarefasPendentes) {
    deviceTransport->sendControl(msg::encode(msg::SessionMessage(msg::Bye{})));
    device.reset();
    host.reset();
    executor.advance(Micros{10'000'000});
}
