// Pareamento de ponta a ponta sobre TLS de verdade, com impostor, código vencido e revogação.
#include "link_fixture.hpp"

using namespace md;
using namespace md::test;

TEST_F(LinkTest, QrCodePareiaEConfirmacaoFicaNoPc) {
    ContactRequest request{"Tablet", window.open(), host.fingerprint(), false};
    const auto [pc, phone] = connect(request);
    ASSERT_TRUE(pc.link && phone.link);
    EXPECT_EQ(pc.name, "Tablet");
    EXPECT_EQ(phone.name, "PC de teste");
    EXPECT_EQ(hostSide.questions, 1);
    EXPECT_EQ(hostSide.lastCode, "");
    EXPECT_EQ(deviceSide.questions, 0);
    EXPECT_TRUE(hostSide.isTrusted(device.fingerprint()));
    EXPECT_TRUE(deviceSide.isTrusted(host.fingerprint()));
    EXPECT_FALSE(window.isOpen());
}

TEST_F(LinkTest, PcRecusaOPareamentoENinguemFicaConfiavel) {
    hostSide.reply = false;
    const auto [pc, phone] = connect({"Tablet", window.open(), host.fingerprint(), false});
    EXPECT_FALSE(pc.link);
    EXPECT_FALSE(phone.link);
    // Só o outro lado precisa de explicação: aqui, foi a própria pessoa que recusou.
    EXPECT_EQ(phone.reason, Reason::PermissionDenied);
    EXPECT_EQ(pc.reason, Reason::UserRequest);
    EXPECT_TRUE(hostSide.trusted.empty());
    EXPECT_TRUE(deviceSide.trusted.empty());
}

TEST_F(LinkTest, CodigoVencidoReutilizadoOuErradoERecusado) {
    const Bytes token = window.open();
    clock.advance(Micros{61'000'000});
    EXPECT_EQ(connect({"A", token, host.fingerprint(), false}).second.reason, Reason::NotPaired);

    const Bytes fresh = window.open();
    ASSERT_TRUE(connect({"A", fresh, host.fingerprint(), false}).second.link);
    hostSide.trusted.clear();
    deviceSide.trusted.clear();
    EXPECT_EQ(connect({"B", fresh, host.fingerprint(), false}).second.reason, Reason::NotPaired);

    (void)window.open();
    EXPECT_EQ(connect({"C", randomBytes(16), host.fingerprint(), false}).second.reason,
              Reason::NotPaired);
    EXPECT_EQ(hostSide.questions, 1);
}

TEST_F(LinkTest, CodigoDoQrNuncaChegaAUmImpostor) {
    const Bytes token = window.open();
    const Identity realHost = *Identity::create();
    // O QR aponta para outro certificado; quem atende é um impostor.
    const auto [pc, phone] = connect({"Tablet", token, realHost.fingerprint(), false});
    EXPECT_FALSE(pc.link);
    EXPECT_FALSE(phone.link);
    // O código continua intacto, prova de que não foi enviado.
    EXPECT_TRUE(window.redeem(token));
}

TEST_F(LinkTest, ConferenciaNumericaMostraOMesmoNumero) {
    (void)window.open();
    const auto [pc, phone] = connect({"Tablet", {}, std::nullopt, true});
    ASSERT_TRUE(pc.link && phone.link);
    EXPECT_EQ(hostSide.lastCode.size(), 6U);
    EXPECT_EQ(hostSide.lastCode, deviceSide.lastCode);
}

TEST_F(LinkTest, ConferenciaExigeOsDoisLadosEJanelaAberta) {
    EXPECT_EQ(connect({"Tablet", {}, std::nullopt, true}).second.reason, Reason::NotPaired);
    EXPECT_EQ(hostSide.questions, 0);

    (void)window.open();
    deviceSide.reply = false;
    const auto [pc, phone] = connect({"Tablet", {}, std::nullopt, true});
    EXPECT_FALSE(pc.link);
    EXPECT_FALSE(phone.link);
    EXPECT_EQ(phone.reason, Reason::UserRequest);
    EXPECT_EQ(pc.reason, Reason::PermissionDenied);
    EXPECT_TRUE(hostSide.trusted.empty());
    EXPECT_TRUE(deviceSide.trusted.empty());
    // Recusar três vezes encerra a janela.
    (void)connect({"Tablet", {}, std::nullopt, true});
    (void)connect({"Tablet", {}, std::nullopt, true});
    EXPECT_FALSE(window.isOpen());
}

TEST_F(LinkTest, IntermediarioProduzNumerosDiferentes) {
    // O atacante termina o TLS dos dois lados e repassa as mensagens sem alterá-las.
    (void)window.open();
    hostSide.reply = std::nullopt;
    deviceSide.reply = std::nullopt;
    const Identity attacker = *Identity::create();
    auto [hostEnd, attackerToHost] = channelPair();
    auto [deviceEnd, attackerToDevice] = channelPair();
    auto pc = std::async(std::launch::async, [&, end = std::move(hostEnd)]() mutable {
        return receiveDevice(std::move(end), host, "PC", window, hostSide);
    });
    auto phone = std::async(std::launch::async, [&, end = std::move(deviceEnd)]() mutable {
        return contactHost(std::move(end), device, {"Tablet", {}, std::nullopt, true}, deviceSide);
    });
    auto toHost = std::make_unique<LinkConnection>(SecureLink::negotiate(
        std::move(attackerToHost), attacker, SecureLink::Side::Client, Micros{2'000'000}));
    auto toDevice = std::make_unique<LinkConnection>(SecureLink::negotiate(
        std::move(attackerToDevice), attacker, SecureLink::Side::Server, Micros{2'000'000}));

    toHost->send(*toDevice->receive(Micros{2'000'000})); // apresentação
    toDevice->send(*toHost->receive(Micros{2'000'000})); // boas-vindas
    const auto commit = toDevice->receive(Micros{2'000'000});
    // Repassar o compromisso alheio falha: ele está preso ao certificado do aparelho. O melhor
    // que o atacante consegue é fazer duas conferências independentes.
    const Bytes nonce = randomBytes(kNonceSize);
    toHost->send(msg::PairCommit{
        toHex(pairingCommitment(attacker.fingerprint(), host.fingerprint(), nonce))});
    const auto hostNonce = toHost->receive(Micros{2'000'000});
    toDevice->send(*hostNonce);
    (void)toDevice->receive(Micros{2'000'000});
    toHost->send(msg::PairReveal{toHex(nonce)});
    for (int i = 0; i < 200 && !(hostSide.codeShown() && deviceSide.codeShown()); ++i) {
        std::this_thread::sleep_for(Millis{10});
    }
    toHost.reset();
    toDevice.reset();
    EXPECT_FALSE(pc.get().link);
    EXPECT_FALSE(phone.get().link);
    ASSERT_EQ(hostSide.lastCode.size(), 6U);
    ASSERT_EQ(deviceSide.lastCode.size(), 6U);
    EXPECT_NE(hostSide.lastCode, deviceSide.lastCode);
}

TEST_F(LinkTest, DesistirDepoisDeVerONumeroGastaTentativa) {
    // Com o número aleatório do PC, o intruso já calcula o código que apareceria. Se desistir fosse
    // de graça, repetiria em silêncio até coincidir com o que o aparelho verdadeiro mostra.
    (void)window.open();
    std::vector<std::future<Greeting>> answers;
    std::vector<std::unique_ptr<LinkConnection>> intruders;
    int revealed = 0;
    for (int i = 0; i < PairingWindow::kMaxAttempts + 1; ++i) {
        auto [hostEnd, intruderEnd] = channelPair();
        answers.push_back(std::async(std::launch::async, [&, end = std::move(hostEnd)]() mutable {
            return receiveDevice(std::move(end), host, "PC", window, hostSide);
        }));
        auto& link = *intruders.emplace_back(std::make_unique<LinkConnection>(SecureLink::negotiate(
            std::move(intruderEnd), device, SecureLink::Side::Client, Micros{2'000'000})));
        msg::LinkHello hello;
        hello.intent = msg::Intent::PairWithCode;
        link.send(hello);
        ASSERT_TRUE(link.expect<msg::LinkWelcome>(Micros{2'000'000}));
        link.send(msg::PairCommit{toHex(randomBytes(32))});
        if (link.expect<msg::PairNonce>(Micros{2'000'000})) ++revealed;
    }
    intruders.clear();
    for (auto& answer : answers) EXPECT_FALSE(answer.get().link);
    EXPECT_EQ(revealed, PairingWindow::kMaxAttempts);
    EXPECT_FALSE(window.isOpen());
    EXPECT_EQ(hostSide.questions, 0);
}

TEST_F(LinkTest, AparelhoConhecidoEntraSemPerguntas) {
    hostSide.trusted.insert(device.fingerprint());
    deviceSide.trusted.insert(host.fingerprint());
    const auto [pc, phone] = connect({"Tablet", {}, host.fingerprint(), false});
    ASSERT_TRUE(pc.link && phone.link);
    EXPECT_EQ(hostSide.questions + deviceSide.questions, 0);
    EXPECT_EQ(pc.peer, device.fingerprint());
}

TEST_F(LinkTest, AparelhoRevogadoNaoEntra) {
    deviceSide.trusted.insert(host.fingerprint());
    EXPECT_EQ(connect({"Tablet", {}, host.fingerprint(), false}).second.reason, Reason::NotPaired);
}

TEST_F(LinkTest, AparelhoEsquecidoPodeParearDeNovoNoMesmoCabo) {
    deviceSide.trusted.insert(host.fingerprint());
    (void)window.open();
    const auto [pc, phone] = connect({"Tablet", {}, std::nullopt, true});
    ASSERT_TRUE(pc.link && phone.link);
    EXPECT_EQ(hostSide.lastCode, deviceSide.lastCode);
    EXPECT_EQ(hostSide.lastCode.size(), 6U);
}

TEST_F(LinkTest, AparelhoNaoSeApresentaAPcDesconhecidoSemPedido) {
    const auto [pc, phone] = connect({"Tablet", {}, std::nullopt, false});
    EXPECT_FALSE(pc.link);
    EXPECT_EQ(phone.reason, Reason::NotPaired);
}

TEST_F(LinkTest, QuedaDuranteANegociacaoNaoViraRecusa) {
    // Quem volta de uma queda só insiste se o motivo for a rede; uma recusa encerraria a retomada.
    auto [hostEnd, deviceEnd] = channelPair();
    hostEnd.reset();
    const Greeting phone = contactHost(std::move(deviceEnd), device,
                                       {"Tablet", {}, host.fingerprint(), false}, deviceSide);
    EXPECT_FALSE(phone.link);
    EXPECT_EQ(phone.reason, Reason::LinkLost);
}

// ---- Aparelho por perto ----

class NearbyTest : public LinkTest {
  protected:
    std::pair<Greeting, Greeting> approach() {
        ContactRequest request{"Tablet", {}, host.fingerprint(), false};
        request.standby = true;
        return connect(request);
    }
    void pairBoth() {
        hostSide.trusted.insert(device.fingerprint());
        deviceSide.trusted.insert(host.fingerprint());
    }
};

TEST_F(NearbyTest, QuemEstaPorPertoEsperaSerChamado) {
    pairBoth();
    const auto [pc, phone] = approach();
    ASSERT_TRUE(pc.link && phone.link);
    EXPECT_TRUE(pc.standby);
    std::atomic<bool> called{false};
    auto kept = std::async(std::launch::async, [&] { keepNearby(*pc.link, called); });
    auto waiting = std::async(std::launch::async, [&] { return awaitCall(*phone.link); });
    EXPECT_EQ(waiting.wait_for(Millis{300}), std::future_status::timeout);
    called = true;
    EXPECT_TRUE(waiting.get());
    phone.link->close();
    kept.get();
    EXPECT_EQ(hostSide.questions + deviceSide.questions, 0);
}

TEST_F(NearbyTest, QuemVaiEmboraOuSaiDoRoteiroDeixaDeEstarPorPerto) {
    pairBoth();
    const std::atomic<bool> called{false};
    {
        const auto [pc, phone] = approach();
        ASSERT_TRUE(pc.link && phone.link);
        phone.link->close();
        keepNearby(*pc.link, called);
    }
    {
        const auto [pc, phone] = approach();
        ASSERT_TRUE(pc.link && phone.link);
        phone.link->send(msg::PairConfirm{true});
        keepNearby(*pc.link, called);
        EXPECT_TRUE(pc.link->closed());
    }
    {
        const auto [pc, phone] = approach();
        ASSERT_TRUE(pc.link && phone.link);
        pc.link->close();
        EXPECT_FALSE(awaitCall(*phone.link));
    }
    {
        const auto [pc, phone] = approach();
        ASSERT_TRUE(pc.link && phone.link);
        pc.link->send(msg::LinkReject{Reason::Busy});
        EXPECT_FALSE(awaitCall(*phone.link));
    }
}

// Fora do alcance da rede, ninguém se despede.
TEST_F(NearbyTest, QuemSomeSemAvisarSaiDepoisDeTresSinaisPerdidos) {
    pairBoth();
    const auto [pc, phone] = approach();
    ASSERT_TRUE(pc.link && phone.link);
    const std::atomic<bool> called{false};
    const Micros start = SteadyClock::instance().now();
    keepNearby(*pc.link, called);
    const Micros elapsed = SteadyClock::instance().now() - start;
    EXPECT_GE(elapsed, Micros{14'000'000});
    EXPECT_LE(elapsed, Micros{25'000'000});
    EXPECT_FALSE(phone.link->receive(Micros{1'000'000}));
}

// O aviso é automático. Se virasse pareamento, um código aberto para outro aparelho aceitaria este.
TEST_F(NearbyTest, AvisoDeQuemFoiEsquecidoNaoPareiaNemPergunta) {
    deviceSide.trusted.insert(host.fingerprint());
    const Bytes token = window.open();
    const auto [pc, phone] = approach();
    EXPECT_FALSE(pc.link);
    EXPECT_FALSE(phone.link);
    EXPECT_EQ(phone.reason, Reason::NotPaired);
    EXPECT_EQ(pc.reason, Reason::UserRequest); // ninguém tentou se conectar: não há erro a mostrar
    EXPECT_EQ(hostSide.questions + deviceSide.questions, 0);
    EXPECT_TRUE(deviceSide.trusted.empty());
    EXPECT_TRUE(window.redeem(token));
}

TEST_F(NearbyTest, OutroComputadorNoMesmoEnderecoNaoRecebeOAviso) {
    pairBoth();
    const Identity other = *Identity::create();
    ContactRequest request{"Tablet", {}, other.fingerprint(), false};
    request.standby = true;
    const auto [pc, phone] = connect(request);
    EXPECT_FALSE(pc.link);
    EXPECT_FALSE(phone.link);
    EXPECT_EQ(phone.reason, Reason::NotPaired);
}

TEST_F(LinkTest, DesistenciaDispensaAPergunta) {
    hostSide.reply = std::nullopt;
    auto [hostEnd, deviceEnd] = channelPair();
    auto pc = std::async(std::launch::async, [&, end = std::move(hostEnd)]() mutable {
        return receiveDevice(std::move(end), host, "PC", window, hostSide);
    });
    LinkConnection phone(SecureLink::negotiate(std::move(deviceEnd), device,
                                               SecureLink::Side::Client, Micros{2'000'000}));
    msg::LinkHello hello;
    hello.intent = msg::Intent::PairWithToken;
    hello.token = toHex(window.open());
    phone.send(hello);
    ASSERT_TRUE(phone.expect<msg::LinkWelcome>(Micros{2'000'000}));
    phone.close();
    EXPECT_EQ(pc.get().reason, Reason::LinkLost);
    EXPECT_EQ(hostSide.dismissed, 1);
}

TEST_F(LinkTest, NomeHostilELimpoAntesDeAparecer) {
    const auto [pc, phone] =
        connect({"Tab\x1b[31m\u202Elet\n", window.open(), host.fingerprint(), false});
    ASSERT_TRUE(pc.link);
    EXPECT_EQ(pc.name, "Tab[31mlet");
}

TEST_F(LinkTest, MensagemForaDeOrdemEncerra) {
    auto [hostEnd, deviceEnd] = channelPair();
    auto pc = std::async(std::launch::async, [&, end = std::move(hostEnd)]() mutable {
        return receiveDevice(std::move(end), host, "PC", window, hostSide);
    });
    LinkConnection phone(SecureLink::negotiate(std::move(deviceEnd), device,
                                               SecureLink::Side::Client, Micros{2'000'000}));
    phone.send(msg::PairConfirm{true});
    EXPECT_FALSE(pc.get().link);
    EXPECT_FALSE(phone.receive(Micros{2'000'000}));
}
