// Pareamento por código de uso único (QR) ou por conferência numérica nos dois lados.
#pragma once

#include <cstdint>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>

#include "md/core/clock.hpp"
#include "md/transport/identity.hpp"
#include "md/transport/socket.hpp"

namespace md {

// Conteúdo do QR Code. A impressão digital permite ao aparelho recusar um impostor antes de
// revelar o código.
struct Invite {
    Endpoint host;
    Bytes token;
    Fingerprint fingerprint{};

    [[nodiscard]] std::string toUri() const;
    [[nodiscard]] static std::optional<Invite> parse(std::string_view uri);
};

// Janela de pareamento aberta pela pessoa no PC. Fora dela nenhum aparelho novo é aceito.
class PairingWindow {
  public:
    static constexpr Micros kDuration{60'000'000};
    static constexpr int kMaxAttempts = 3;

    explicit PairingWindow(const Clock& clock) : clock_(clock) {}

    // Abre ou renova a janela e devolve um código novo. O anterior deixa de valer.
    Bytes open();
    void close();
    [[nodiscard]] Micros remaining() const;

    // Consome o código. Acerta no máximo uma vez, mesmo com tentativas simultâneas.
    [[nodiscard]] bool redeem(BytesView token);
    // Reserva uma tentativa de conferência por número, antes de revelar qualquer coisa. Vale também
    // para quem desiste: sabendo que número apareceria, o intruso tentaria de novo sem ser visto.
    [[nodiscard]] bool claimComparison();
    [[nodiscard]] bool isOpen() const { return remaining() > Micros{0}; }
    // Uma tentativa terminou sem parear. Se era a última, encerra a janela.
    void attemptFailed();

  private:
    [[nodiscard]] Micros remainingLocked() const;
    void closeIfSpent();

    const Clock& clock_;
    mutable std::mutex mutex_;
    Bytes token_;
    std::optional<Micros> expires_;
    int attempts_ = 0;
};

// Dados que os dois lados precisam ter idênticos para chegar ao mesmo número.
struct ComparisonInput {
    Fingerprint host{};
    Fingerprint device{};
    Bytes hostNonce;
    Bytes deviceNonce;
    Bytes channelSecret;
};

inline constexpr std::size_t kNonceSize = 32;
inline constexpr std::string_view kChannelSecretLabel = "EXPORTER-multidisplay-pairing";

// Compromisso do aparelho com seu número aleatório antes de conhecer o do Host.
[[nodiscard]] std::array<std::uint8_t, 32>
pairingCommitment(const Fingerprint& device, const Fingerprint& host, BytesView deviceNonce);
// Seis dígitos mostrados às duas pessoas.
[[nodiscard]] std::string comparisonCode(const ComparisonInput& input);

} // namespace md
