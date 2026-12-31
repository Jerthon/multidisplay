#include "md/transport/link.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <memory>
#include <type_traits>
#include <variant>

#include "md/core/log.hpp"

namespace md {
namespace {

static_assert(sizeof(MD_VERSION) > 1, "quem compila o núcleo informa a própria versão");

constexpr Micros kStep{8'000'000};
// Tempo para a pessoa ler e responder. Igual à janela de pareamento.
constexpr Micros kDecision{60'000'000};
constexpr Micros kPoll{100'000};
// Quem está por perto dá sinal neste ritmo. Três sinais perdidos, e já foi embora.
constexpr Micros kHeartbeat{5'000'000};
constexpr Micros kSilence = 3 * kHeartbeat;
constexpr std::size_t kMaxFrame = std::size_t{64} * 1024;

// Resposta da pessoa, que pode chegar de outra thread ou depois que a conexão já terminou.
class Decision {
  public:
    [[nodiscard]] std::function<void(bool)> recorder() const {
        return [value = value_](bool accepted) {
            int pending = 0;
            value->compare_exchange_strong(pending, accepted ? 1 : -1);
        };
    }
    [[nodiscard]] bool answered() const { return *value_ != 0; }
    [[nodiscard]] bool accepted() const { return *value_ == 1; }

  private:
    std::shared_ptr<std::atomic<int>> value_ = std::make_shared<std::atomic<int>>(0);
};

Greeting refuse(Reason reason) {
    Greeting greeting;
    greeting.reason = reason;
    return greeting;
}

// Avisa o motivo ao outro lado antes de encerrar.
Greeting reject(LinkConnection& link, Reason reason) {
    link.send(msg::LinkReject{reason});
    link.close();
    return refuse(reason);
}

std::string makeCode(LinkConnection& link, const Fingerprint& host, const Fingerprint& device,
                     const Bytes& hostNonce, const Bytes& deviceNonce) {
    return comparisonCode({host, device, hostNonce, deviceNonce,
                           link.secure().exportSecret(kChannelSecretLabel, 32)});
}

// Lê um número aleatório em hexadecimal do tamanho exato.
std::optional<Bytes> readNonce(const std::string& text) {
    auto nonce = fromHex(text);
    if (!nonce || nonce->size() != kNonceSize) return std::nullopt;
    return nonce;
}

// ---- Lado do PC ----

// Espera as confirmações necessárias, atento a desistência do outro lado. Cada lado trata a própria
// recusa como UserRequest: quem decidiu não precisa de explicação, só o outro.
Reason awaitHostDecision(LinkConnection& link, const Decision& decision, bool peerMustConfirm) {
    const Micros limit = SteadyClock::instance().now() + kDecision;
    bool peerConfirmed = !peerMustConfirm;
    while (SteadyClock::instance().now() < limit) {
        if (decision.answered() && !decision.accepted()) return Reason::UserRequest;
        if (decision.accepted() && peerConfirmed) return Reason::None;
        const auto message = link.receive(kPoll);
        if (message) {
            const auto* confirm = std::get_if<msg::PairConfirm>(&*message);
            if (confirm == nullptr || peerConfirmed) return Reason::ProtocolError;
            if (!confirm->accepted) return Reason::PermissionDenied;
            peerConfirmed = true;
        } else if (link.closed()) {
            return Reason::LinkLost;
        }
    }
    return Reason::Timeout;
}

// Registra o par e comunica o resultado.
Reason concludeHost(LinkConnection& link, PairingWindow& window, LinkAuthority& authority,
                    const Fingerprint& peer, const std::string& name, Reason outcome) {
    if (outcome == Reason::None && !authority.trust(peer, name)) outcome = Reason::Internal;
    if (outcome == Reason::None) {
        window.close();
    } else {
        window.attemptFailed();
    }
    const Reason told = outcome == Reason::UserRequest ? Reason::PermissionDenied : outcome;
    link.send(msg::PairResult{outcome == Reason::None, told});
    return outcome;
}

Reason pairWithToken(LinkConnection& link, const msg::LinkHello& hello, PairingWindow& window,
                     LinkAuthority& authority, const msg::LinkWelcome& welcome) {
    const auto token = fromHex(hello.token);
    if (!token || !window.redeem(*token)) return Reason::NotPaired;
    link.send(welcome);
    const Decision decision;
    authority.askPairing(hello.displayName, {}, decision.recorder());
    const Reason outcome = awaitHostDecision(link, decision, false);
    authority.dismissPairing();
    return concludeHost(link, window, authority, link.secure().peer(), hello.displayName, outcome);
}

Reason pairWithCode(LinkConnection& link, const Identity& identity, const msg::LinkHello& hello,
                    PairingWindow& window, LinkAuthority& authority,
                    const msg::LinkWelcome& welcome) {
    if (!window.isOpen()) return Reason::NotPaired;
    link.send(welcome);
    const auto commit = link.expect<msg::PairCommit>(kStep);
    if (!commit) return Reason::ProtocolError;
    if (!window.claimComparison()) return Reason::NotPaired;
    const Bytes hostNonce = randomBytes(kNonceSize);
    link.send(msg::PairNonce{toHex(hostNonce)});
    const auto reveal = link.expect<msg::PairReveal>(kStep);
    const auto deviceNonce = reveal ? readNonce(reveal->nonce) : std::nullopt;
    const Fingerprint device = link.secure().peer();
    const Fingerprint host = identity.fingerprint();
    const auto claimed = fromHex(commit->commitment);
    // Se não bater, alguém escolheu o número depois de ver o nosso: é tentativa de ataque.
    if (!deviceNonce || !claimed ||
        !equalSecrets(*claimed, pairingCommitment(device, host, *deviceNonce))) {
        window.attemptFailed();
        return Reason::ProtocolError;
    }
    const Decision decision;
    authority.askPairing(hello.displayName, makeCode(link, host, device, hostNonce, *deviceNonce),
                         decision.recorder());
    const Reason outcome = awaitHostDecision(link, decision, true);
    authority.dismissPairing();
    return concludeHost(link, window, authority, device, hello.displayName, outcome);
}

// ---- Lado do aparelho ----

// Espera o veredito do PC. Enquanto a pessoa daqui não responde, ele ainda não pode vir.
Reason awaitResult(LinkConnection& link, const Decision* decision) {
    const Micros limit = SteadyClock::instance().now() + kDecision + kStep;
    bool confirmed = decision == nullptr;
    while (SteadyClock::instance().now() < limit) {
        if (!confirmed && decision->answered()) {
            link.send(msg::PairConfirm{decision->accepted()});
            if (!decision->accepted()) return Reason::UserRequest;
            confirmed = true;
        }
        const auto message = link.receive(kPoll);
        if (message) {
            if (const auto* result = std::get_if<msg::PairResult>(&*message)) {
                if (result->accepted) return confirmed ? Reason::None : Reason::ProtocolError;
                return result->reason == Reason::None ? Reason::PermissionDenied : result->reason;
            }
            if (const auto* refusal = std::get_if<msg::LinkReject>(&*message)) {
                return refusal->reason;
            }
            return Reason::ProtocolError;
        }
        if (link.closed()) return Reason::LinkLost;
    }
    return Reason::Timeout;
}

// O aparelho se compromete com o número dele antes de conhecer o do PC. Sem isso, um intruso no
// meio poderia procurar um número que fizesse os dois códigos coincidirem.
Reason compareCodes(LinkConnection& link, const Identity& identity, const std::string& hostName,
                    LinkAuthority& authority) {
    const Fingerprint host = link.secure().peer();
    const Fingerprint device = identity.fingerprint();
    const Bytes deviceNonce = randomBytes(kNonceSize);
    link.send(msg::PairCommit{toHex(pairingCommitment(device, host, deviceNonce))});
    const auto answer = link.expect<msg::PairNonce>(kStep);
    const auto hostNonce = answer ? readNonce(answer->nonce) : std::nullopt;
    if (!hostNonce) return Reason::ProtocolError;
    link.send(msg::PairReveal{toHex(deviceNonce)});

    const Decision decision;
    authority.askPairing(hostName, makeCode(link, host, device, *hostNonce, deviceNonce),
                         decision.recorder());
    const Reason outcome = awaitResult(link, &decision);
    authority.dismissPairing();
    return outcome;
}

// Lê a resposta à apresentação. `reason` recebe o motivo quando o PC recusa.
std::optional<msg::LinkWelcome> awaitWelcome(LinkConnection& link, Reason& reason) {
    const auto message = link.receive(kStep);
    reason = link.closed() ? Reason::LinkLost : Reason::Timeout;
    if (!message) return std::nullopt;
    if (const auto* refusal = std::get_if<msg::LinkReject>(&*message)) {
        reason = refusal->reason;
        return std::nullopt;
    }
    reason = Reason::ProtocolError;
    const auto* welcome = std::get_if<msg::LinkWelcome>(&*message);
    if (welcome == nullptr) return std::nullopt;
    if (welcome->protocol != kProtocolVersion) {
        reason = Reason::Unsupported;
        return std::nullopt;
    }
    return *welcome;
}

} // namespace

bool LinkConnection::send(const msg::LinkMessage& message) {
    const Bytes body = msg::encode(message);
    Bytes frame;
    frame.reserve(body.size() + 4);
    ByteWriter writer(frame);
    writer.u32(static_cast<std::uint32_t>(body.size()));
    writer.bytes(body);
    return link_->write(frame);
}

// Quem ainda não se identificou também chega aqui: tamanho limitado e, no primeiro erro, fim.
std::optional<msg::LinkMessage> LinkConnection::receive(std::optional<Micros> timeout) {
    link_->setReadDeadline(timeout ? std::optional(SteadyClock::instance().now() + *timeout)
                                   : std::nullopt);
    std::array<std::uint8_t, 4096> chunk{};
    while (true) {
        if (buffer_.size() >= 4) {
            const std::size_t size = ByteReader(buffer_).u32();
            if (size > kMaxFrame) break;
            if (buffer_.size() >= size + 4) {
                auto message = msg::decodeLink(BytesView(buffer_).subspan(4, size));
                buffer_.erase(buffer_.begin(),
                              buffer_.begin() + static_cast<std::ptrdiff_t>(size + 4));
                if (!message) break;
                return message;
            }
        }
        const std::size_t size = link_->read(chunk);
        if (size == 0) return std::nullopt;
        buffer_.insert(buffer_.end(), chunk.begin(),
                       chunk.begin() + static_cast<std::ptrdiff_t>(size));
    }
    log::warn("enlace", "mensagem inválida; conexão encerrada");
    link_->close();
    return std::nullopt;
}

Greeting receiveDevice(std::unique_ptr<ByteChannel> channel, const Identity& identity,
                       const std::string& ownName, PairingWindow& window,
                       LinkAuthority& authority) {
    auto secure =
        SecureLink::negotiate(std::move(channel), identity, SecureLink::Side::Server, kStep);
    if (!secure) return refuse(Reason::ProtocolError);
    auto link = std::make_unique<LinkConnection>(std::move(secure));
    const Fingerprint peer = link->secure().peer();
    msg::LinkWelcome welcome;
    welcome.appVersion = MD_VERSION;
    welcome.displayName = ownName;

    // Duas apresentações: um aparelho esquecido pelo PC pode pedir pareamento no mesmo cabo.
    bool standby = false;
    for (int attempt = 0; attempt < 2; ++attempt) {
        const auto hello = link->expect<msg::LinkHello>(kStep);
        // Quem só passava por perto e ouviu que foi esquecido vai embora sem pedir mais nada.
        if (!hello) return refuse(standby ? Reason::UserRequest : Reason::ProtocolError);
        if (hello->protocol != kProtocolVersion) return reject(*link, Reason::Unsupported);

        Reason outcome = Reason::None;
        standby = hello->intent == msg::Intent::Standby;
        switch (hello->intent) {
        case msg::Intent::Standby:
        case msg::Intent::Session:
            if (!authority.isTrusted(peer)) {
                link->send(msg::LinkReject{Reason::NotPaired});
                continue;
            }
            welcome.known = true;
            link->send(welcome);
            break;
        case msg::Intent::PairWithToken:
            outcome = pairWithToken(*link, *hello, window, authority, welcome);
            break;
        case msg::Intent::PairWithCode:
            outcome = pairWithCode(*link, identity, *hello, window, authority, welcome);
            break;
        }
        if (outcome != Reason::None) return reject(*link, outcome);
        Greeting greeting;
        greeting.link = std::move(link);
        greeting.peer = peer;
        greeting.name = hello->displayName;
        greeting.resume = hello->resume;
        greeting.standby = standby;
        return greeting;
    }
    link->close();
    return refuse(Reason::NotPaired);
}

Greeting contactHost(std::unique_ptr<ByteChannel> channel, const Identity& identity,
                     const ContactRequest& request, LinkAuthority& authority) {
    bool stranger = false;
    const auto accept = [&](const Fingerprint& host) {
        stranger = request.expected ? host != *request.expected
                                    : !request.allowPairing && !authority.isTrusted(host);
        return !stranger;
    };
    auto secure = SecureLink::negotiate(std::move(channel), identity, SecureLink::Side::Client,
                                        kStep, accept);
    // Sem recusa nossa, foi a conexão que caiu no meio, e a retomada pode insistir.
    if (!secure) return refuse(stranger ? Reason::NotPaired : Reason::LinkLost);
    auto link = std::make_unique<LinkConnection>(std::move(secure));
    const Fingerprint host = link->secure().peer();

    msg::LinkHello hello;
    hello.appVersion = MD_VERSION;
    hello.displayName = request.ownName;
    hello.resume = request.resume;
    if (!request.token.empty()) {
        hello.intent = msg::Intent::PairWithToken;
        hello.token = toHex(request.token);
    } else if (request.standby) {
        hello.intent = msg::Intent::Standby;
    } else if (!authority.isTrusted(host)) {
        hello.intent = msg::Intent::PairWithCode;
    }
    const bool known = hello.intent == msg::Intent::Session || request.standby;
    link->send(hello);
    Reason reason = Reason::None;
    auto welcome = awaitWelcome(*link, reason);
    if (!welcome && reason == Reason::NotPaired && known) {
        // O PC removeu este aparelho da lista. Voltar exige um pareamento novo, com conferência.
        authority.forgotten(host);
        if (request.allowPairing) {
            hello.intent = msg::Intent::PairWithCode;
            link->send(hello);
            welcome = awaitWelcome(*link, reason);
        }
    }
    if (!welcome) return refuse(reason);

    if (hello.intent == msg::Intent::PairWithToken || hello.intent == msg::Intent::PairWithCode) {
        reason = hello.intent == msg::Intent::PairWithToken
                     ? awaitResult(*link, nullptr)
                     : compareCodes(*link, identity, welcome->displayName, authority);
        if (reason == Reason::None && !authority.trust(host, welcome->displayName)) {
            reason = Reason::Internal;
        }
        if (reason != Reason::None) return refuse(reason);
    }
    Greeting greeting;
    greeting.link = std::move(link);
    greeting.peer = host;
    greeting.name = welcome->displayName;
    return greeting;
}

Reason enterCable(LinkConnection& link, Role role) {
    if (role == Role::Host) link.send(msg::LinkReady{});
    const auto message = link.receive(kStep);
    if (!message) return link.closed() ? Reason::LinkLost : Reason::Timeout;
    if (const auto* refusal = std::get_if<msg::LinkReject>(&*message)) return refusal->reason;
    if (!std::holds_alternative<msg::LinkReady>(*message)) return Reason::ProtocolError;
    if (role == Role::Device) link.send(msg::LinkReady{});
    return Reason::None;
}

void keepNearby(LinkConnection& link, const std::atomic<bool>& called) {
    const Clock& clock = SteadyClock::instance();
    Micros limit = clock.now() + kSilence;
    while (!called && !link.closed() && clock.now() < limit) {
        const auto message = link.receive(kPoll);
        if (!message) continue;
        if (!std::holds_alternative<msg::LinkReady>(*message)) break;
        limit = clock.now() + kSilence;
    }
    if (called && link.send(msg::LinkReady{})) {
        // Quem desliga é o aparelho: encerrar aqui poderia descartar o convite no caminho.
        limit = clock.now() + kStep;
        while (!link.closed() && clock.now() < limit) (void)link.receive(kPoll);
    }
    link.close();
}

bool awaitCall(LinkConnection& link) {
    while (link.send(msg::LinkReady{})) {
        const auto message = link.receive(kHeartbeat);
        if (message) return std::holds_alternative<msg::LinkReady>(*message);
        if (link.closed()) return false;
    }
    return false;
}

} // namespace md
