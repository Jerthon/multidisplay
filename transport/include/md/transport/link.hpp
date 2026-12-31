// Fase de enlace: apresentação, pareamento e entrega de uma conexão autenticada para a sessão.
// O código é bloqueante e roda em uma thread por conexão, o que mantém o protocolo legível.
#pragma once

#include <atomic>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "md/core/messages.hpp"
#include "md/transport/pairing.hpp"
#include "md/transport/secure_link.hpp"

namespace md {

// Troca mensagens de enlace sobre o TLS.
class LinkConnection {
  public:
    explicit LinkConnection(std::unique_ptr<SecureLink> link) : link_(std::move(link)) {}

    bool send(const msg::LinkMessage& message);
    // Vazio quando o prazo vence, o canal encerra ou o par viola o protocolo.
    [[nodiscard]] std::optional<msg::LinkMessage> receive(std::optional<Micros> timeout);
    // Espera um tipo específico; qualquer outro encerra a conexão.
    template <class T>
    [[nodiscard]] std::optional<T> expect(Micros timeout) {
        auto message = receive(timeout);
        if (!message) return std::nullopt;
        if (auto* wanted = std::get_if<T>(&*message)) return std::move(*wanted);
        close();
        return std::nullopt;
    }

    void close() { link_->close(); }
    [[nodiscard]] bool closed() const { return link_->closed(); }
    [[nodiscard]] SecureLink& secure() { return *link_; }
    // Entrega o TLS para a sessão, com os bytes que chegaram depois da última mensagem.
    [[nodiscard]] std::pair<std::unique_ptr<SecureLink>, Bytes> release() {
        return {std::move(link_), std::move(buffer_)};
    }

  private:
    std::unique_ptr<SecureLink> link_;
    Bytes buffer_;
};

// Decisões que cabem ao programa, e não ao protocolo. Chamado na thread da conexão.
class LinkAuthority {
  public:
    LinkAuthority() = default;
    LinkAuthority(const LinkAuthority&) = delete;
    LinkAuthority& operator=(const LinkAuthority&) = delete;
    virtual ~LinkAuthority() = default;

    [[nodiscard]] virtual bool isTrusted(const Fingerprint& peer) = 0;
    // Guarda o par depois da confirmação. Falso quando não foi possível gravar.
    [[nodiscard]] virtual bool trust(const Fingerprint& peer, const std::string& name) = 0;
    // O PC, já autenticado, não reconhece mais este aparelho: o vínculo daqui perdeu o sentido.
    virtual void forgotten(const Fingerprint& peer) = 0;
    // Pergunta à pessoa deste lado. `code` vem vazio quando não há número a comparar.
    virtual void askPairing(const std::string& name, const std::string& code,
                            std::function<void(bool)> answer) = 0;
    // A pergunta perdeu o sentido: o outro lado desistiu ou o prazo venceu.
    virtual void dismissPairing() = 0;
};

// Resultado comum aos dois lados. Sem `link`, `reason` explica a recusa.
struct Greeting {
    std::unique_ptr<LinkConnection> link;
    Fingerprint peer{};
    std::string name;
    bool resume = false;  // o aparelho está voltando de uma queda por conta própria
    bool standby = false; // não quer uma sessão, só avisar que está por perto
    Reason reason = Reason::None;
};

// Lado do PC: recebe um aparelho, pareando-o se a janela estiver aberta.
[[nodiscard]] Greeting receiveDevice(std::unique_ptr<ByteChannel> channel, const Identity& identity,
                                     const std::string& ownName, PairingWindow& window,
                                     LinkAuthority& authority);

// O que o aparelho pretende ao procurar um PC.
struct ContactRequest {
    std::string ownName;
    Bytes token;                         // do QR Code
    std::optional<Fingerprint> expected; // recusa qualquer outro PC
    bool allowPairing = false;           // conferência numérica com um PC desconhecido
    bool resume = false;
    bool standby = false;
};

// Lado do aparelho: apresenta-se a um PC.
[[nodiscard]] Greeting contactHost(std::unique_ptr<ByteChannel> channel, const Identity& identity,
                                   const ContactRequest& request, LinkAuthority& authority);

// Combina com o outro lado o início da sessão no próprio cabo. None quando deu certo.
[[nodiscard]] Reason enterCable(LinkConnection& link, Role role);

// Lado do PC: acompanha um aparelho que está por perto até ele ir embora ou `called` virar
// verdadeiro, quando recebe o convite.
void keepNearby(LinkConnection& link, const std::atomic<bool>& called);
// Lado do aparelho: fica por perto. Verdadeiro quando o PC chama, falso se a conexão cair.
[[nodiscard]] bool awaitCall(LinkConnection& link);

} // namespace md
