// Código do QR e conferência por número. Tudo o que entra aqui vem de fora: câmera ou rede.
#include "md/transport/pairing.hpp"

#include <algorithm>
#include <format>

#include <openssl/evp.h>
#include <openssl/hmac.h>

namespace md {
namespace {

constexpr std::string_view kScheme = "multidisplay://pair?";
// 128 bits: impossível de adivinhar em três tentativas e um minuto.
constexpr std::size_t kTokenSize = 16;

void append(Bytes& out, std::string_view text) {
    out.insert(out.end(), text.begin(), text.end());
}
void append(Bytes& out, BytesView data) {
    out.insert(out.end(), data.begin(), data.end());
}

} // namespace

std::string Invite::toUri() const {
    return std::format("{}v=1&h={}&t={}&f={}", kScheme, host.toString(), toHex(token),
                       toHex(fingerprint));
}

// Qualquer um pode imprimir um QR. Todo campo é obrigatório, e o endereço precisa ser local: o
// código não consegue levar o aparelho a um servidor na internet.
std::optional<Invite> Invite::parse(std::string_view uri) {
    if (uri.size() > 512 || !uri.starts_with(kScheme)) return std::nullopt;
    uri.remove_prefix(kScheme.size());
    Invite invite;
    bool version = false;
    bool host = false;
    bool token = false;
    bool fingerprint = false;
    while (!uri.empty()) {
        const std::string_view field = uri.substr(0, uri.find('&'));
        uri.remove_prefix(std::min(field.size() + 1, uri.size()));
        if (field.size() < 2 || field[1] != '=') return std::nullopt;
        const std::string_view value = field.substr(2);
        if (field[0] == 'v') {
            version = value == "1";
        } else if (field[0] == 'h') {
            const auto endpoint = Endpoint::parse(value);
            if (!endpoint || !isLocalAddress(endpoint->address)) return std::nullopt;
            invite.host = *endpoint;
            host = true;
        } else if (field[0] == 't') {
            const auto data = fromHex(value);
            if (!data || data->size() != kTokenSize) return std::nullopt;
            invite.token = *data;
            token = true;
        } else if (field[0] == 'f') {
            const auto data = fingerprintFromHex(value);
            if (!data) return std::nullopt;
            invite.fingerprint = *data;
            fingerprint = true;
        }
    }
    if (!version || !host || !token || !fingerprint) return std::nullopt;
    return invite;
}

Bytes PairingWindow::open() {
    const std::lock_guard lock(mutex_);
    token_ = randomBytes(kTokenSize);
    expires_ = clock_.now() + kDuration;
    attempts_ = 0;
    return token_;
}

void PairingWindow::close() {
    const std::lock_guard lock(mutex_);
    expires_.reset();
    token_.clear();
}

Micros PairingWindow::remainingLocked() const {
    return expires_ ? std::max(*expires_ - clock_.now(), Micros{0}) : Micros{0};
}

Micros PairingWindow::remaining() const {
    const std::lock_guard lock(mutex_);
    return remainingLocked();
}

// Conta a tentativa antes de comparar, e a comparação leva o mesmo tempo acertando ou errando.
bool PairingWindow::redeem(BytesView token) {
    const std::lock_guard lock(mutex_);
    if (remainingLocked() == Micros{0} || token_.empty()) return false;
    ++attempts_;
    if (equalSecrets(token, token_)) {
        token_.clear();
        return true;
    }
    closeIfSpent();
    return false;
}

bool PairingWindow::claimComparison() {
    const std::lock_guard lock(mutex_);
    if (remainingLocked() == Micros{0} || attempts_ >= kMaxAttempts) return false;
    ++attempts_;
    return true;
}

void PairingWindow::attemptFailed() {
    const std::lock_guard lock(mutex_);
    closeIfSpent();
}

void PairingWindow::closeIfSpent() {
    if (attempts_ >= kMaxAttempts) expires_.reset();
}

// O rótulo no começo separa as contas: o resultado de uma nunca serve no lugar da outra.
std::array<std::uint8_t, 32> pairingCommitment(const Fingerprint& device, const Fingerprint& host,
                                               BytesView deviceNonce) {
    Bytes data;
    append(data, "md-pair-v1|commit|");
    append(data, device);
    append(data, host);
    append(data, deviceNonce);
    return sha256(data);
}

// O segredo do canal TLS entra na conta: um intruso no meio cria dois canais, e os números diferem.
std::string comparisonCode(const ComparisonInput& input) {
    Bytes key = input.deviceNonce;
    append(key, input.hostNonce);
    Bytes data;
    append(data, "md-pair-v1|code|");
    append(data, input.host);
    append(data, input.device);
    append(data, input.channelSecret);
    std::array<std::uint8_t, 32> digest{};
    HMAC(EVP_sha256(), key.data(), static_cast<int>(key.size()), data.data(), data.size(),
         digest.data(), nullptr);
    ByteReader reader(digest);
    return std::format("{:06}", reader.u64() % 1'000'000);
}

} // namespace md
