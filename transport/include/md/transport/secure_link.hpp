// TLS 1.3 com autenticação mútua sobre qualquer canal de bytes. Aqui nada é decidido sobre
// confiança: a camada de pareamento avalia a impressão digital do par.
#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string_view>

#include "md/transport/channel.hpp"
#include "md/transport/identity.hpp"

struct ssl_st;
struct bio_st;

namespace md {

class SecureLink {
  public:
    // O PC é sempre o servidor e o aparelho, o cliente, na rede ou no cabo.
    enum class Side : std::uint8_t { Server, Client };
    // Avalia o par durante a negociação. Recusar aqui evita até mostrar o próprio certificado.
    using Accept = std::function<bool(const Fingerprint&)>;

    // Bloqueia até concluir a negociação. Nulo em falha, recusa ou prazo vencido.
    [[nodiscard]] static std::unique_ptr<SecureLink> negotiate(std::unique_ptr<ByteChannel> channel,
                                                               const Identity& identity, Side side,
                                                               Micros timeout,
                                                               Accept accept = nullptr);
    ~SecureLink();
    SecureLink(const SecureLink&) = delete;
    SecureLink& operator=(const SecureLink&) = delete;

    // Uma única thread lê; qualquer thread escreve. Mesmas regras de retorno do ByteChannel.
    std::size_t read(std::span<std::uint8_t> out);
    bool write(BytesView data);
    void setReadDeadline(std::optional<Micros> deadline) { channel_->setReadDeadline(deadline); }
    void close() { channel_->close(); }
    [[nodiscard]] bool closed() const { return channel_->closed(); }

    [[nodiscard]] const Fingerprint& peer() const { return peer_; }
    // Segredo derivado desta conexão específica. Dois extremos só obtêm o mesmo valor se não
    // houver ninguém no meio.
    [[nodiscard]] Bytes exportSecret(std::string_view label, std::size_t size) const;

  private:
    explicit SecureLink(std::unique_ptr<ByteChannel> channel);
    [[nodiscard]] bool handshake(const Identity& identity, Side side);
    [[nodiscard]] bool flush();

    std::unique_ptr<ByteChannel> channel_;
    std::shared_ptr<ssl_st> ssl_;
    bio_st* incoming_ = nullptr; // pertencem ao ssl_
    bio_st* outgoing_ = nullptr;
    Accept accept_;
    Fingerprint peer_{};

    // Protege o estado do TLS, que leitura e escrita compartilham.
    mutable std::mutex tlsMutex_;
    // Mantém os registros cifrados na ordem em que foram numerados.
    std::mutex writeMutex_;
    Bytes readBuffer_;
    Bytes writeBuffer_;
    std::uint64_t written_ = 0;
};

} // namespace md
