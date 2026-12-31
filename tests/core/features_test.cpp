// Consentimento: quem pode ligar cada função e o que uma recusa, uma queda ou um atraso provocam.
#include <deque>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "md/core/features.hpp"

using namespace md;

namespace {

// Dois quadros ligados por uma fila, para poder atrasar e cruzar mensagens.
class FeaturesTest : public testing::Test {
  protected:
    FeaturesTest() {
        for (const Feature f : {Feature::Screen, Feature::Touch, Feature::Playback}) {
            host.setAvailable(f, true);
        }
        device.setAvailable(Feature::Microphone, true);
        device.setAvailable(Feature::Camera, true);
        deliver();
    }

    FeatureBoard::Hooks hooks(std::deque<msg::SessionMessage>& out, std::vector<Feature>& asked) {
        return {.send = [&out](const msg::SessionMessage& m) { out.push_back(m); },
                .changed = nullptr,
                .approvalNeeded = [&asked](Feature f) { asked.push_back(f); }};
    }

    void feed(FeatureBoard& board, const msg::SessionMessage& message) const {
        if (const auto* r = std::get_if<msg::FeatureRequest>(&message)) board.onMessage(*r);
        if (const auto* u = std::get_if<msg::FeatureUpdate>(&message)) {
            msg::FeatureUpdate update = *u;
            if (oldVersion) update.wanted.reset();
            board.onMessage(update);
        }
    }
    void deliverToDevice() {
        while (!fromHost.empty()) {
            const auto message = fromHost.front();
            fromHost.pop_front();
            feed(device, message);
        }
    }
    void deliverToHost() {
        while (!fromDevice.empty()) {
            const auto message = fromDevice.front();
            fromDevice.pop_front();
            feed(host, message);
        }
    }
    void deliver() {
        while (!fromHost.empty() || !fromDevice.empty()) {
            deliverToDevice();
            deliverToHost();
        }
    }

    bool marked(Feature feature) const {
        EXPECT_EQ(host.status(feature).wanted, device.status(feature).wanted);
        return host.status(feature).wanted;
    }

    ManualClock clock;
    bool oldVersion = false; // os avisos chegam como os de antes da 0.1.4, sem a marca
    std::deque<msg::SessionMessage> fromHost;
    std::deque<msg::SessionMessage> fromDevice;
    std::vector<Feature> hostAsked;
    std::vector<Feature> deviceAsked;
    FeatureBoard host{Role::Host, clock, hooks(fromHost, hostAsked)};
    FeatureBoard device{Role::Device, clock, hooks(fromDevice, deviceAsked)};
};

} // namespace

TEST_F(FeaturesTest, SessaoComecaComTudoDesligado) {
    for (const Feature f : kAllFeatures) {
        EXPECT_FALSE(host.isOn(f));
        EXPECT_FALSE(device.isOn(f));
        EXPECT_FALSE(device.openEpoch(f));
    }
}

TEST_F(FeaturesTest, PcNaoLigaCameraSemAprovacaoNoAparelho) {
    host.turnOn(Feature::Camera);
    EXPECT_EQ(host.status(Feature::Camera).state, FeatureState::Requested);
    deliver();
    ASSERT_EQ(deviceAsked, std::vector{Feature::Camera});
    EXPECT_FALSE(device.isOn(Feature::Camera));
    EXPECT_FALSE(host.isOn(Feature::Camera));

    device.resolveApproval(Feature::Camera, true);
    deliver();
    EXPECT_TRUE(host.isOn(Feature::Camera));
    EXPECT_EQ(host.openEpoch(Feature::Camera), device.openEpoch(Feature::Camera));
}

TEST_F(FeaturesTest, OParSabeQueLigouAntesDeReceberOQueVemDepois) {
    // Ao ligar a câmera, o dono manda também a configuração dela e, em seguida, os quadros. Se o
    // aviso fosse o último, eles encontrariam a porta do outro lado fechada.
    std::deque<msg::SessionMessage> sent;
    FeatureBoard::Hooks reacting = hooks(sent, deviceAsked);
    reacting.changed = [&](Feature, FeatureStatus status) {
        if (status.state == FeatureState::On) sent.emplace_back(msg::CameraConfig{});
    };
    FeatureBoard owner{Role::Device, clock, std::move(reacting)};
    owner.setAvailable(Feature::Camera, true);
    sent.clear();
    owner.turnOn(Feature::Camera);
    ASSERT_EQ(sent.size(), 2U);
    EXPECT_TRUE(std::holds_alternative<msg::FeatureUpdate>(sent[0]));
    EXPECT_TRUE(std::holds_alternative<msg::CameraConfig>(sent[1]));
}

TEST_F(FeaturesTest, RecusaInformaMotivoESilenciaInsistencia) {
    host.turnOn(Feature::Microphone);
    deliver();
    device.resolveApproval(Feature::Microphone, false);
    deliver();
    EXPECT_EQ(host.status(Feature::Microphone).reason, Reason::PermissionDenied);

    host.turnOn(Feature::Microphone);
    deliver();
    EXPECT_EQ(deviceAsked.size(), 1U);
    EXPECT_EQ(host.status(Feature::Microphone).state, FeatureState::Off);

    clock.advance(Micros{11'000'000});
    host.turnOn(Feature::Microphone);
    deliver();
    EXPECT_EQ(deviceAsked.size(), 2U);
}

TEST_F(FeaturesTest, PerguntaInterrompidaRespondeAQuemPediu) {
    host.turnOn(Feature::Camera);
    deliver();
    // O aplicativo saiu da frente com a pergunta na tela.
    device.turnOff(Feature::Camera, Reason::Background);
    deliver();
    EXPECT_EQ(host.status(Feature::Camera).state, FeatureState::Off);
    EXPECT_EQ(host.status(Feature::Camera).reason, Reason::Background);
    // Não foi uma recusa: o pedido seguinte pergunta de novo, sem esperar.
    host.turnOn(Feature::Camera);
    deliver();
    EXPECT_EQ(deviceAsked.size(), 2U);
}

TEST_F(FeaturesTest, PerguntaQuePerdeuOSentidoAvisaQuemIaResponder) {
    std::deque<msg::SessionMessage> sent;
    int told = 0;
    FeatureBoard::Hooks watching = hooks(sent, deviceAsked);
    watching.changed = [&](Feature, FeatureStatus status) {
        if (status.state == FeatureState::Off) ++told;
    };
    FeatureBoard owner{Role::Device, clock, std::move(watching)};
    owner.setAvailable(Feature::Camera, true);
    // Na segunda volta a situação é a mesma de antes, e o aviso precisa vir assim mesmo.
    for (int round = 1; round <= 2; ++round) {
        told = 0;
        owner.onMessage(msg::FeatureRequest{Feature::Camera, true});
        owner.onMessage(msg::FeatureRequest{Feature::Camera, false});
        EXPECT_EQ(told, 1) << round;
        owner.onMessage(msg::FeatureRequest{Feature::Camera, true});
        owner.revokeSensitive(Reason::LinkLost);
        EXPECT_EQ(told, 2) << round;
    }
}

TEST_F(FeaturesTest, AparelhoNaoAssumeOControleDoPcSozinho) {
    device.turnOn(Feature::Touch);
    deliver();
    EXPECT_FALSE(host.isOn(Feature::Touch));
    EXPECT_EQ(hostAsked, std::vector{Feature::Touch});
    // Um par adulterado que se declare autorizado também não muda nada no dono.
    host.onMessage(msg::FeatureUpdate{Feature::Touch, FeatureState::On, Reason::None, 99});
    EXPECT_FALSE(host.isOn(Feature::Touch));
    EXPECT_FALSE(host.accepts(Feature::Touch, 99));
}

TEST_F(FeaturesTest, DesligarDoPcFechaAPortaAntesDaResposta) {
    device.turnOn(Feature::Microphone);
    deliver();
    const auto epoch = host.openEpoch(Feature::Microphone);
    ASSERT_TRUE(epoch);
    host.turnOff(Feature::Microphone);
    EXPECT_FALSE(host.accepts(Feature::Microphone, *epoch));
    deliver();
    EXPECT_FALSE(device.isOn(Feature::Microphone));
}

TEST_F(FeaturesTest, QuemDesligaDizOMotivoAoDono) {
    host.turnOn(Feature::Playback);
    deliver();
    device.turnOff(Feature::Playback, Reason::Background);
    deliver();
    EXPECT_EQ(host.status(Feature::Playback).state, FeatureState::Off);
    EXPECT_EQ(host.status(Feature::Playback).reason, Reason::Background);
}

TEST_F(FeaturesTest, DadosDaAtivacaoAnteriorNaoPassamNaNova) {
    device.turnOn(Feature::Camera);
    deliver();
    const auto first = *host.openEpoch(Feature::Camera);
    device.turnOff(Feature::Camera);
    device.turnOn(Feature::Camera);
    deliver();
    EXPECT_FALSE(host.accepts(Feature::Camera, first));
    EXPECT_TRUE(host.accepts(Feature::Camera, first + 1));
}

TEST_F(FeaturesTest, CancelarPedidoVenceAprovacaoQueEstavaACaminho) {
    host.turnOn(Feature::Camera);
    deliverToDevice();
    device.resolveApproval(Feature::Camera, true); // aprovação ainda em trânsito
    host.turnOff(Feature::Camera);                 // a pessoa no PC desiste
    deliverToHost();
    EXPECT_FALSE(host.isOn(Feature::Camera));
    EXPECT_FALSE(host.openEpoch(Feature::Camera));
    deliver();
    EXPECT_FALSE(device.isOn(Feature::Camera));

    // Confirmado o desligamento, uma nova ativação pelo dono volta a valer.
    device.turnOn(Feature::Camera);
    deliver();
    EXPECT_TRUE(host.isOn(Feature::Camera));
}

TEST_F(FeaturesTest, DesligamentosCruzadosNaoTravamAFuncao) {
    device.turnOn(Feature::Microphone);
    deliver();
    host.turnOff(Feature::Microphone);
    device.turnOff(Feature::Microphone);
    deliver();
    device.turnOn(Feature::Microphone);
    deliver();
    EXPECT_TRUE(host.isOn(Feature::Microphone));
}

TEST_F(FeaturesTest, QuedaDesligaSensiveisEPreservaTelaESom) {
    host.turnOn(Feature::Screen);
    host.turnOn(Feature::Playback);
    host.turnOn(Feature::Touch);
    device.turnOn(Feature::Microphone);
    device.turnOn(Feature::Camera);
    deliver();
    device.revokeSensitive(Reason::LinkLost);
    EXPECT_TRUE(device.isOn(Feature::Screen));
    EXPECT_TRUE(device.isOn(Feature::Playback));
    EXPECT_FALSE(device.isOn(Feature::Touch));
    EXPECT_FALSE(device.isOn(Feature::Microphone));
    EXPECT_FALSE(device.isOn(Feature::Camera));
}

TEST_F(FeaturesTest, SoUmaPessoaDesmarca) {
    for (const Reason reason :
         {Reason::LinkLost, Reason::Background, Reason::Thermal, Reason::SensorBusy,
          Reason::Internal, Reason::None, Reason::UserRequest, Reason::PermissionDenied}) {
        const bool person = reason == Reason::UserRequest || reason == Reason::PermissionDenied;
        for (const bool byOwner : {true, false}) {
            SCOPED_TRACE(std::string(toString(reason)) + (byOwner ? " pelo dono" : " pelo outro"));
            device.turnOn(Feature::Camera);
            deliver();
            ASSERT_TRUE(marked(Feature::Camera));
            (byOwner ? device : host).turnOff(Feature::Camera, reason);
            deliver();
            EXPECT_FALSE(host.isOn(Feature::Camera));
            EXPECT_EQ(marked(Feature::Camera), !person);
        }
    }
}

TEST_F(FeaturesTest, DesmarcarValeMesmoComAFuncaoEmPausa) {
    for (const bool byOwner : {true, false}) {
        device.turnOn(Feature::Camera);
        device.turnOff(Feature::Camera, Reason::Background);
        deliver();
        ASSERT_TRUE(marked(Feature::Camera));
        (byOwner ? device : host).turnOff(Feature::Camera);
        deliver();
        EXPECT_FALSE(marked(Feature::Camera)) << byOwner;
        EXPECT_EQ(host.status(Feature::Camera).reason, Reason::UserRequest) << byOwner;
    }
}

TEST_F(FeaturesTest, MarcarSemLigarChegaAoOutroLado) {
    host.mark(Feature::Touch, true);
    deliver();
    EXPECT_TRUE(marked(Feature::Touch));
    EXPECT_FALSE(host.isOn(Feature::Touch));
    EXPECT_FALSE(host.openEpoch(Feature::Touch));
    // Marcada, a tela ainda depende da janela do sistema: quem a pediu espera a resposta.
    device.turnOn(Feature::Screen);
    deliver();
    host.mark(Feature::Screen, true);
    deliver();
    EXPECT_EQ(device.status(Feature::Screen).state, FeatureState::Requested);
    host.deny(Feature::Screen, Reason::PermissionDenied);
    deliver();
    EXPECT_FALSE(marked(Feature::Screen));
}

TEST_F(FeaturesTest, PedidoNaoAtendidoNaoFicaMarcado) {
    host.turnOn(Feature::Camera);
    EXPECT_TRUE(host.status(Feature::Camera).wanted);
    deliver();
    device.deny(Feature::Camera, Reason::Background);
    deliver();
    EXPECT_FALSE(marked(Feature::Camera));
}

TEST_F(FeaturesTest, FimDaSessaoNaoDesmarcaNemMandaPedidos) {
    host.turnOn(Feature::Playback);
    device.turnOn(Feature::Camera);
    deliver();
    device.closeAll(Reason::UserRequest);
    EXPECT_FALSE(device.isOn(Feature::Playback));
    EXPECT_FALSE(device.isOn(Feature::Camera));
    EXPECT_TRUE(device.status(Feature::Playback).wanted);
    EXPECT_TRUE(device.status(Feature::Camera).wanted);
    deliver();
    EXPECT_TRUE(host.isOn(Feature::Playback));
}

TEST_F(FeaturesTest, AvisoQueSaiuAntesNaoDesfazQuemDesmarcou) {
    device.turnOn(Feature::Camera);
    deliver();
    // O aplicativo sai da frente e volta, bem na hora em que a pessoa no PC desliga a câmera.
    device.turnOff(Feature::Camera, Reason::Background);
    device.turnOn(Feature::Camera);
    host.turnOff(Feature::Camera);
    deliverToHost();
    EXPECT_FALSE(host.isOn(Feature::Camera));
    EXPECT_FALSE(host.openEpoch(Feature::Camera));
    EXPECT_FALSE(host.status(Feature::Camera).wanted);
    deliver();
    EXPECT_FALSE(device.isOn(Feature::Camera));
    EXPECT_FALSE(marked(Feature::Camera));
}

TEST_F(FeaturesTest, DonoDeVersaoAnteriorTambemMantemAMarca) {
    oldVersion = true;
    host.turnOn(Feature::Screen);
    deliver();
    EXPECT_TRUE(device.status(Feature::Screen).wanted);
    device.turnOff(Feature::Screen, Reason::Background);
    deliver();
    EXPECT_TRUE(device.status(Feature::Screen).wanted);
    host.turnOff(Feature::Screen);
    host.announceAll();
    deliver();
    EXPECT_FALSE(device.status(Feature::Screen).wanted);
    // Um pedido que ele não atende não chegou a marcar nada.
    device.turnOn(Feature::Touch);
    deliver();
    host.deny(Feature::Touch, Reason::Unsupported);
    deliver();
    EXPECT_FALSE(device.status(Feature::Touch).wanted);
}

TEST_F(FeaturesTest, RecursoIndisponivelNaoLiga) {
    device.setAvailable(Feature::Camera, false, Reason::PermissionDenied);
    deliver();
    host.turnOn(Feature::Camera);
    device.turnOn(Feature::Camera);
    deliver();
    EXPECT_EQ(host.status(Feature::Camera).state, FeatureState::Unavailable);
    EXPECT_EQ(host.status(Feature::Camera).reason, Reason::PermissionDenied);
}
