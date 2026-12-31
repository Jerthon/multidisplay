// Convite do QR Code, validade do código, conferência numérica e lista de confiança.
#include <set>

#include <gtest/gtest.h>

#include "md/transport/pairing.hpp"
#include "md/transport/trust_store.hpp"

using namespace md;

TEST(Invite, IdaEVolta) {
    Invite invite;
    invite.host = {"192.168.0.10", 47800};
    invite.token = randomBytes(16);
    invite.fingerprint = sha256(Bytes{1});
    const auto parsed = Invite::parse(invite.toUri());
    ASSERT_TRUE(parsed);
    EXPECT_EQ(parsed->host, invite.host);
    EXPECT_EQ(parsed->token, invite.token);
    EXPECT_EQ(parsed->fingerprint, invite.fingerprint);
    invite.host = {"fd00::12", 1};
    EXPECT_EQ(Invite::parse(invite.toUri())->host, invite.host);
}

TEST(Invite, RecusaEnderecoPublicoECamposFaltando) {
    Invite invite;
    invite.token = randomBytes(16);
    invite.host = {"8.8.8.8", 443};
    EXPECT_FALSE(Invite::parse(invite.toUri()));
    invite.host = {"192.168.0.10", 47800};
    const std::string good = invite.toUri();
    ASSERT_TRUE(Invite::parse(good));
    for (const char* field : {"v=1", "&h=", "&t=", "&f="}) {
        std::string broken = good;
        broken.replace(broken.find(field), 3, "&x=");
        EXPECT_FALSE(Invite::parse(broken)) << field;
    }
    EXPECT_FALSE(Invite::parse("https://exemplo.com/?v=1"));
    EXPECT_FALSE(Invite::parse(""));
    EXPECT_FALSE(Invite::parse("multidisplay://pair?"));
}

TEST(LocalAddress, SoFaixasPrivadas) {
    for (const char* ok : {"10.1.2.3", "172.16.0.1", "172.31.255.1", "192.168.1.1", "169.254.1.1",
                           "127.0.0.1", "fd12::1", "fe80::1", "::1"}) {
        EXPECT_TRUE(isLocalAddress(ok)) << ok;
    }
    for (const char* bad : {"172.32.0.1", "11.0.0.1", "192.169.0.1", "1.1.1.1", "2001:db8::1",
                            "localhost", "", "10.0.0"}) {
        EXPECT_FALSE(isLocalAddress(bad)) << bad;
    }
}

TEST(Endpoint, RejeitaTextoAmbiguo) {
    EXPECT_FALSE(Endpoint::parse("10.0.0.1"));
    EXPECT_FALSE(Endpoint::parse("10.0.0.1:0"));
    EXPECT_FALSE(Endpoint::parse("10.0.0.1:70000"));
    EXPECT_FALSE(Endpoint::parse("10.0.0.1:12x"));
    EXPECT_FALSE(Endpoint::parse("pc.local:80"));
    EXPECT_FALSE(Endpoint::parse(":80"));
}

TEST(PairingWindow, CodigoValeUmaVezEPorSessentaSegundos) {
    ManualClock clock;
    PairingWindow window(clock);
    EXPECT_FALSE(window.isOpen());
    const Bytes token = window.open();
    EXPECT_TRUE(window.redeem(token));
    EXPECT_FALSE(window.redeem(token));

    const Bytes second = window.open();
    clock.advance(Micros{59'999'999});
    EXPECT_TRUE(window.isOpen());
    clock.advance(Micros{1});
    EXPECT_FALSE(window.isOpen());
    EXPECT_FALSE(window.redeem(second));
}

TEST(PairingWindow, TresErrosEncerram) {
    ManualClock clock;
    PairingWindow window(clock);
    const Bytes token = window.open();
    for (int i = 0; i < 3; ++i) EXPECT_FALSE(window.redeem(randomBytes(16)));
    EXPECT_FALSE(window.redeem(token));
    EXPECT_FALSE(window.isOpen());
}

TEST(PairingWindow, CodigoENumeroGastamAsMesmasTentativas) {
    ManualClock clock;
    PairingWindow window(clock);
    EXPECT_FALSE(window.claimComparison());
    const Bytes token = window.open();
    EXPECT_FALSE(window.redeem(randomBytes(16)));
    EXPECT_TRUE(window.claimComparison());
    EXPECT_TRUE(window.claimComparison());
    EXPECT_FALSE(window.claimComparison());
    // A terceira ainda está em andamento; só o fracasso dela encerra a janela.
    EXPECT_TRUE(window.isOpen());
    window.attemptFailed();
    EXPECT_FALSE(window.isOpen());
    EXPECT_FALSE(window.redeem(token));
}

TEST(PairingWindow, NovoCodigoInvalidaOAnterior) {
    ManualClock clock;
    PairingWindow window(clock);
    const Bytes first = window.open();
    const Bytes second = window.open();
    EXPECT_FALSE(window.redeem(first));
    EXPECT_TRUE(window.redeem(second));
}

TEST(ComparisonCode, DependeDeCadaEntrada) {
    ComparisonInput base{sha256(Bytes{1}), sha256(Bytes{2}), Bytes(32, 3), Bytes(32, 4),
                         Bytes(32, 5)};
    std::set<std::string> codes{comparisonCode(base)};
    EXPECT_EQ(codes.begin()->size(), 6U);
    auto changed = base;
    changed.host[0] ^= 1U;
    codes.insert(comparisonCode(changed));
    changed = base;
    changed.device[31] ^= 1U;
    codes.insert(comparisonCode(changed));
    changed = base;
    changed.hostNonce[0] ^= 1U;
    codes.insert(comparisonCode(changed));
    changed = base;
    changed.deviceNonce[0] ^= 1U;
    codes.insert(comparisonCode(changed));
    changed = base;
    changed.channelSecret[0] ^= 1U;
    codes.insert(comparisonCode(changed));
    EXPECT_EQ(codes.size(), 6U);
}

TEST(TrustStore, GuardaRevogaEIgnoraLixo) {
    std::string saved;
    const auto save = [&](const std::string& json) {
        saved = json;
        return true;
    };
    TrustStore store("[]", save);
    const Fingerprint a = sha256(Bytes{1});
    const Fingerprint b = sha256(Bytes{2});
    EXPECT_TRUE(store.add(a, "Tablet"));
    EXPECT_TRUE(store.add(b, "Celular"));
    EXPECT_TRUE(store.add(a, "Tablet novo"));
    EXPECT_EQ(store.list().size(), 2U);

    TrustStore reopened(saved, save);
    EXPECT_TRUE(reopened.contains(a) && reopened.contains(b));
    EXPECT_TRUE(reopened.remove(a));
    EXPECT_FALSE(reopened.contains(a));
    EXPECT_FALSE(TrustStore(saved, save).contains(a));

    for (const char* bad : {"", "{", "{}", "[1,null,{\"id\":\"zz\",\"name\":\"x\"}]"}) {
        EXPECT_TRUE(TrustStore(bad, save).list().empty()) << bad;
    }
}

TEST(TrustStore, GuardaAsEscolhasDeCadaPar) {
    std::string saved;
    const auto save = [&](const std::string& json) {
        saved = json;
        return true;
    };
    TrustStore store("[]", save);
    const Fingerprint a = sha256(Bytes{1});
    const Fingerprint b = sha256(Bytes{2});
    ASSERT_TRUE(store.add(a, "Tablet") && store.add(b, "Celular"));
    EXPECT_EQ(store.choice(a, Feature::Touch), Choice{});

    const auto grant = [](Choice& choice) { choice = {true, true}; };
    store.decide(a, Feature::Touch, grant);
    store.decide(a, Feature::Screen, [](Choice& choice) { choice.wanted = false; });
    const TrustStore reopened(saved, save);
    EXPECT_EQ(reopened.choice(a, Feature::Touch), (Choice{true, true}));
    EXPECT_EQ(reopened.choice(a, Feature::Screen), (Choice{false, false}));
    EXPECT_EQ(reopened.choice(a, Feature::Playback), Choice{});
    EXPECT_EQ(reopened.choice(b, Feature::Touch), Choice{});

    // Sem mudança, o disco não é tocado.
    saved.clear();
    store.decide(a, Feature::Touch, grant);
    store.decide(sha256(Bytes{3}), Feature::Touch, grant);
    EXPECT_TRUE(saved.empty());

    // Um novo pareamento começa do zero, e esquecer não deixa nada para trás.
    ASSERT_TRUE(store.add(a, "Tablet"));
    EXPECT_EQ(store.choice(a, Feature::Touch), Choice{});
    store.decide(b, Feature::Touch, grant);
    ASSERT_TRUE(store.remove(b));
    EXPECT_EQ(store.choice(b, Feature::Touch), Choice{});
    EXPECT_EQ(saved.find("allowed"), std::string::npos);
}

// Como a 0.1.3 gravava, e como um arquivo editado à mão poderia ficar.
TEST(TrustStore, EscolhaAusenteOuIlegivelNaoValeComoPermissao) {
    const Fingerprint a = sha256(Bytes{1});
    const std::string start = R"([{"id":")" + toHex(a) + R"(","name":"Tablet","paired_at":1)";
    const auto save = [](const std::string&) { return true; };
    EXPECT_TRUE(TrustStore(start + "}]", save).contains(a));
    for (const char* choices :
         {"null", "[]", "7", R"({"touch":true})", R"({"touch":[]})",
          R"({"touch":{"wanted":1,"allowed":"true"}})", R"({"outra":{"allowed":true}})"}) {
        const TrustStore store(start + R"(,"choices":)" + choices + "}]", save);
        EXPECT_TRUE(store.contains(a)) << choices;
        EXPECT_EQ(store.choice(a, Feature::Touch), Choice{}) << choices;
    }
}

TEST(TrustStore, PermissaoRetiradaValeMesmoSemGravar) {
    bool working = true;
    TrustStore store("[]", [&](const std::string&) { return working; });
    const Fingerprint a = sha256(Bytes{1});
    ASSERT_TRUE(store.add(a, "Tablet"));
    store.decide(a, Feature::Touch, [](Choice& choice) { choice = {true, true}; });
    working = false;
    store.decide(a, Feature::Touch, [](Choice& choice) { choice = {}; });
    EXPECT_EQ(store.choice(a, Feature::Touch), Choice{});
}

TEST(TrustStore, FalhaAoGravarNaoConfiaMasRevogaSempre) {
    bool working = true;
    TrustStore store("[]", [&](const std::string&) { return working; });
    const Fingerprint a = sha256(Bytes{1});
    ASSERT_TRUE(store.add(a, "A"));
    working = false;
    EXPECT_FALSE(store.add(sha256(Bytes{2}), "B"));
    EXPECT_EQ(store.list().size(), 1U);
    EXPECT_FALSE(store.remove(a));
    EXPECT_FALSE(store.contains(a));
}
