// Identidade e impressão digital: armazenamento, unicidade e comparação.
#include <gtest/gtest.h>

#include "md/transport/identity.hpp"

using namespace md;

TEST(Identity, SobreviveAoArmazenamento) {
    const auto original = Identity::create();
    ASSERT_TRUE(original);
    std::string pem = original->secretPem();
    const auto restored = Identity::fromSecretPem(pem);
    ASSERT_TRUE(restored);
    EXPECT_EQ(restored->fingerprint(), original->fingerprint());
    wipe(pem);
    EXPECT_TRUE(pem.empty());
}

TEST(Identity, CadaInstalacaoEUnica) {
    EXPECT_NE(Identity::create()->fingerprint(), Identity::create()->fingerprint());
}

TEST(Identity, RejeitaChaveQueNaoPertenceAoCertificado) {
    const std::string a = Identity::create()->secretPem();
    const std::string b = Identity::create()->secretPem();
    const std::string mixed =
        a.substr(0, a.find("-----BEGIN PRIVATE")) + b.substr(b.find("-----BEGIN PRIVATE"));
    EXPECT_FALSE(Identity::fromSecretPem(mixed));
    EXPECT_FALSE(Identity::fromSecretPem("lixo"));
    EXPECT_FALSE(Identity::fromSecretPem(""));
}

TEST(Hex, IdaVoltaEEntradasInvalidas) {
    const Bytes data{0x00, 0xAB, 0xFF};
    EXPECT_EQ(toHex(data), "00abff");
    EXPECT_EQ(fromHex("00ABff"), data);
    EXPECT_FALSE(fromHex("0"));
    EXPECT_FALSE(fromHex("zz"));
    EXPECT_FALSE(fingerprintFromHex("00ab"));
}

TEST(Secrets, ComparacaoExigeMesmoTamanho) {
    EXPECT_TRUE(equalSecrets(Bytes{1, 2}, Bytes{1, 2}));
    EXPECT_FALSE(equalSecrets(Bytes{1, 2}, Bytes{1, 3}));
    EXPECT_FALSE(equalSecrets(Bytes{1, 2}, Bytes{1, 2, 3}));
}
