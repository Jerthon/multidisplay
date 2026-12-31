// Identidade criptográfica de um computador ou aparelho: um par de chaves P-256 e um certificado
// autoassinado sem dados pessoais. A confiança vem da impressão digital, não de autoridades.
#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include "md/core/bytes.hpp"

struct x509_st;
struct evp_pkey_st;

namespace md {

// SHA-256 do certificado em DER.
using Fingerprint = std::array<std::uint8_t, 32>;

[[nodiscard]] std::string toHex(BytesView data);
[[nodiscard]] std::optional<Bytes> fromHex(std::string_view text);
[[nodiscard]] std::optional<Fingerprint> fingerprintFromHex(std::string_view text);
[[nodiscard]] Bytes randomBytes(std::size_t size);
[[nodiscard]] std::array<std::uint8_t, 32> sha256(BytesView data);
// Comparação que não revela, pelo tempo gasto, quantos bytes estavam certos.
[[nodiscard]] bool equalSecrets(BytesView a, BytesView b);
// Apaga da memória um segredo que não é mais necessário.
void wipe(std::string& secret);

class Identity {
  public:
    [[nodiscard]] static std::optional<Identity> create();
    // Lê certificado e chave do texto produzido por secretPem().
    [[nodiscard]] static std::optional<Identity> fromSecretPem(std::string_view pem);

    // Inclui a chave privada. Só pode ir para o cofre do sistema; apagar com wipe() após o uso.
    [[nodiscard]] std::string secretPem() const;
    [[nodiscard]] const Fingerprint& fingerprint() const { return fingerprint_; }

    [[nodiscard]] x509_st* certificate() const { return certificate_.get(); }
    [[nodiscard]] evp_pkey_st* key() const { return key_.get(); }

  private:
    Identity(std::shared_ptr<x509_st> certificate, std::shared_ptr<evp_pkey_st> key);

    std::shared_ptr<x509_st> certificate_;
    std::shared_ptr<evp_pkey_st> key_;
    Fingerprint fingerprint_{};
};

[[nodiscard]] Fingerprint fingerprintOf(x509_st* certificate);

} // namespace md
