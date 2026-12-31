// RTP para H.264 (RFC 6184) e Opus (RFC 7587), com retransmissão por NACK. Independe da
// biblioteca WebRTC, que só cifra e transporta os pacotes prontos.
#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <vector>

#include "md/core/bytes.hpp"
#include "md/core/clock.hpp"
#include "md/core/clock_sync.hpp"
#include "md/core/mux.hpp"
#include "md/core/transport.hpp"

namespace md::rtp {

// Cabeçalho lido de um pacote recebido. `payload` aponta para dentro do próprio pacote.
struct Packet {
    std::uint8_t payloadType = 0;
    bool marker = false;
    std::uint16_t sequence = 0;
    std::uint32_t timestamp = 0;
    std::uint32_t ssrc = 0;
    std::uint32_t generation = 0;
    std::uint64_t captureUs = 0;
    Micros held{0}; // da captura até sair de quem envia
    BytesView payload;
};

// Extensão própria em todos os pacotes: geração (24 bits), instante da captura (48 bits, em
// microssegundos) e quanto o pacote esperou para sair (16 bits, em décimos de milissegundo).
// Permite descartar dados antigos, medir a latência por quadro e separar a fila da rede da de quem
// envia.
inline constexpr std::uint8_t kFrameInfoExtension = 1;
inline constexpr const char* kFrameInfoUri = "urn:multidisplay:rtp-hdrext:frame-info";

inline constexpr std::size_t kMaxPayload = 1180;

[[nodiscard]] std::optional<Packet> parse(BytesView data);
[[nodiscard]] bool isRtcp(BytesView data);

// Anota em um pacote pronto quanto ele esperou, no momento em que sai.
void stampHeld(Bytes& packet, Micros held);

// Transforma mensagens de um fluxo em pacotes RTP numerados.
class Packetizer {
  public:
    Packetizer(std::uint8_t payloadType, std::uint32_t ssrc, std::uint32_t clockRate)
        : payloadType_(payloadType), ssrc_(ssrc), clockRate_(clockRate) {}

    // Um quadro H.264 em Annex B vira vários pacotes; o último leva o marcador.
    [[nodiscard]] std::vector<Bytes> packetizeVideo(const Message& frame);
    // Um pacote Opus cabe sempre em um único pacote RTP.
    [[nodiscard]] Bytes packetizeAudio(const Message& frame);

  private:
    Bytes begin(const Message& frame);

    std::uint8_t payloadType_;
    std::uint32_t ssrc_;
    std::uint32_t clockRate_;
    std::uint16_t sequence_ = 0;
};

// Guarda os últimos pacotes enviados para atender pedidos de retransmissão.
class History {
  public:
    void store(const Bytes& packet);
    [[nodiscard]] const Bytes* find(std::uint16_t sequence) const;

  private:
    static constexpr std::size_t kCapacity = 2048;
    std::vector<Bytes> packets_ = std::vector<Bytes>(kCapacity);
};

// Remonta quadros de vídeo em ordem. Pede de volta o que faltar e, se não vier a tempo, pula para
// o próximo quadro de referência em vez de mostrar imagem corrompida.
class VideoReceiver {
  public:
    // Quadro pronto, pacotes a pedir de volta e pedido de um quadro de referência.
    struct Hooks {
        std::function<void(Message&&)> frame;
        std::function<void(std::span<const std::uint16_t>)> nack;
        std::function<void()> requestKeyframe;
    };

    VideoReceiver(StreamId stream, Hooks hooks) : stream_(stream), hooks_(std::move(hooks)) {}

    void receive(BytesView data, Micros now);
    // Cuida dos prazos quando nenhum pacote chega. Chamar a cada poucos milissegundos.
    void tick(Micros now);
    [[nodiscard]] ReceiveCounters counters(Micros now) const;

  private:
    // Um pacote que falta: desde quando e quantas vezes já foi pedido.
    struct Missing {
        Micros since{0};
        Micros firstNack{0};
        Micros lastNack{0};
        int nacks = 0;
    };

    void trackSequence(std::int64_t sequence, Micros now);
    void drain(Micros now);
    void consume(const Packet& packet);
    void finishFrame();
    void giveUp(Micros now, Micros age);
    void askKeyframe(Micros now);
    [[nodiscard]] Bytes& slot(std::int64_t sequence) {
        return buffer_[static_cast<std::size_t>(sequence) % buffer_.size()];
    }

    static constexpr std::size_t kCapacity = 4096;

    StreamId stream_;
    Hooks hooks_;
    std::vector<Bytes> buffer_ = std::vector<Bytes>(kCapacity);
    std::map<std::int64_t, Missing> missing_;
    std::int64_t highest_ = -1;
    std::int64_t next_ = -1;
    Micros rtt_{5'000};
    Micros lastKeyframeRequest_{-1'000'000};
    ReceiveCounters counters_;
    QueueDelayEstimator queue_;

    Message frame_;
    std::uint32_t frameTimestamp_ = 0;
    std::uint32_t frameNumber_ = 0;
    bool frameOpen_ = false;
    bool frameBroken_ = false;
    bool fragmentOpen_ = false;
    bool referenceOpen_ = false; // o quadro que está chegando é de referência
    // Depois de uma lacuna não se sabe onde o quadro começa; ignora tudo até o fim dele.
    bool skipToMarker_ = false;
    bool waitingKeyframe_ = true;
};

// Desfaz a volta do contador de 16 bits escolhendo o valor mais próximo da referência.
[[nodiscard]] std::int64_t unwrap(std::uint16_t sequence, std::int64_t reference);

// Retorno RTCP: pedidos de retransmissão e de quadro de referência (RFC 4585) e mensagens curtas do
// próprio MultiDisplay (pacote APP da RFC 3550).
[[nodiscard]] Bytes buildNack(std::uint32_t senderSsrc, std::uint32_t mediaSsrc,
                              std::span<const std::uint16_t> sequences);
[[nodiscard]] Bytes buildPli(std::uint32_t senderSsrc, std::uint32_t mediaSsrc);
[[nodiscard]] Bytes buildNote(std::uint32_t senderSsrc, BytesView message);

// Retorno já interpretado: pacotes a reenviar, um quadro completo ou uma mensagem, que aponta para
// dentro do próprio pacote.
struct Feedback {
    std::vector<std::uint16_t> nacks;
    bool keyframe = false;
    BytesView note;
};
[[nodiscard]] Feedback parseFeedback(BytesView compound);

} // namespace md::rtp
