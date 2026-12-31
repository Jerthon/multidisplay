// Sessão pela rede local: mídia em DTLS-SRTP e comandos em canais de dados, sem nenhum servidor
// externo. O enlace TLS continua aberto só para a sinalização.
#pragma once

#include <memory>
#include <string>

#include "md/core/transport.hpp"
#include "md/transport/link.hpp"

namespace md {

// Par de endereços a que a mídia fica restrita.
struct LanRoute {
    Role role = Role::Host;
    // Endereço da interface autorizada. Nenhum pacote de mídia sai por outra.
    std::string localAddress;
    // Endereço já autenticado pelo TLS. Todo candidato recebido é forçado para ele.
    std::string peerAddress;
};

// Implementa o contrato de transporte com trilhas e canais de dados WebRTC.
class WebRtcTransport final : public Transport {
  public:
    WebRtcTransport(std::unique_ptr<LinkConnection> signaling, LanRoute route);
    ~WebRtcTransport() override;

    void start(TransportListener& listener) override;
    void close() override;
    bool sendControl(BytesView data) override;
    bool sendFeedback(BytesView data) override;
    bool sendTouch(BytesView data, bool droppable) override;
    bool sendMedia(Message&& message) override;
    void discard(StreamId stream) override;
    void setTargetBitrate(StreamId stream, std::uint32_t bps) override;
    void setLinkLimit(StreamId stream, LinkLimit limit) override;
    [[nodiscard]] Micros backlog(StreamId stream) const override;
    [[nodiscard]] SendStats takeSendStats(StreamId stream) override;
    [[nodiscard]] ReceiveCounters received(StreamId stream) const override;
    [[nodiscard]] RouteKind route() const override { return RouteKind::Lan; }

    // Para o fim do processo, sem nenhum transporte aberto. A biblioteca desfaz as conexões depois,
    // em threads próprias: sair antes delas tiraria o OpenSSL do lugar durante o uso.
    static void finish();

  private:
    class Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace md
