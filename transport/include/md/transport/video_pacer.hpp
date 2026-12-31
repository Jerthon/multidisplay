// Espaça os pacotes de vídeo no tempo. Um quadro grande despejado de uma vez enche a fila do
// roteador e atrasa toque e voz. Não é seguro para threads: o dono sincroniza.
#pragma once

#include <cstdint>
#include <deque>
#include <optional>
#include <span>
#include <vector>

#include "md/core/clock.hpp"
#include "md/core/mux.hpp"
#include "md/core/transport.hpp"
#include "md/media/rtp.hpp"

namespace md {

class VideoPacer {
  public:
    // NeedKeyframe: quadros foram descartados, e os próximos dependiam deles.
    enum class Result : std::uint8_t { Queued, Dropped, NeedKeyframe };

    explicit VideoPacer(rtp::Packetizer packetizer) : packetizer_(packetizer) {}

    // Descarta quadros inteiros quando a fila atrasa, sem nunca partir um quadro ao meio.
    Result enqueue(Message&& frame, Micros now);
    // Recoloca na frente os pacotes que o outro lado pediu de novo, dentro de uma cota.
    void resend(std::span<const std::uint16_t> sequences);
    // Próximo pacote liberado para envio agora, se houver.
    [[nodiscard]] std::optional<Bytes> next(Micros now);
    // Quanto esperar até o próximo pacote. Vazio quando não há nada na fila.
    [[nodiscard]] std::optional<Micros> waitTime(Micros now) const;

    void setTargetBitrate(std::uint32_t bps);
    void setLinkLimit(LinkLimit limit);
    void discard();
    [[nodiscard]] Micros backlog(Micros now) const;
    [[nodiscard]] SendStats takeStats(Micros now);

  private:
    // Quadro inteiro, ainda não dividido em pacotes.
    struct Pending {
        Message frame;
        Micros queuedAt{0};
    };

    void setPace();
    // Desde quando o dado mais antigo espera. Vazio quando nada espera.
    [[nodiscard]] std::optional<Micros> oldest() const;
    void refill(Micros now);
    [[nodiscard]] bool idle() const {
        return packets_.empty() && frames_.empty() && resend_.empty();
    }

    rtp::Packetizer packetizer_;
    rtp::History history_;
    std::deque<Pending> frames_;
    std::deque<Bytes> packets_; // do quadro que já começou a sair
    Micros packetsQueuedAt_{0};
    Micros packetsCapturedAt_{0};
    std::deque<std::uint16_t> resend_;
    bool waitingKeyframe_ = false;
    SendStats stats_;

    double targetBps_ = 0.0;
    LinkLimit limit_;
    double bytesPerMicro_ = 0.0;
    double credit_ = 0.0;
    double resendPerMicro_ = 0.0;
    double resendCredit_ = 0.0;
    std::optional<Micros> refilledAt_;
};

} // namespace md
