// Multiplexação de fluxos sobre um único canal de bytes ordenado (cabo USB). Mensagens grandes são
// divididas para que toque, controle e voz nunca esperem um quadro de vídeo inteiro.
#pragma once

#include <array>
#include <cstdint>
#include <deque>
#include <functional>
#include <optional>

#include "md/core/bytes.hpp"
#include "md/core/clock.hpp"
#include "md/core/types.hpp"

namespace md {

// Unidade entregue às camadas superiores: um comando, um pacote de áudio ou um quadro de vídeo.
struct Message {
    StreamId stream = StreamId::Control;
    std::uint32_t generation = 0;
    std::uint32_t sequence = 0;
    std::uint64_t captureUs = 0;
    bool keyframe = false;
    Bytes payload;
};

namespace mux {

// Cabeçalho e fragmento cabem juntos em um registro TLS de 16 KiB.
inline constexpr std::size_t kHeaderSize = 28;
inline constexpr std::size_t kMaxFragment = std::size_t{16} * 1024 - kHeaderSize;

enum Flag : std::uint8_t {
    kStart = 1U << 0U,
    kEnd = 1U << 1U,
    kKeyframe = 1U << 2U,
    kAbort = 1U << 3U,
    kKnownFlags = kStart | kEnd | kKeyframe | kAbort,
};

// Teto por fluxo. Impede que um par comprometido faça o outro lado reservar memória sem limite.
[[nodiscard]] constexpr std::size_t maxMessageSize(StreamId stream) {
    switch (stream) {
    case StreamId::Control: return std::size_t{64} * 1024;
    case StreamId::Touch: return 1024;
    case StreamId::Playback:
    case StreamId::Microphone: return 4096;
    case StreamId::Screen:
    case StreamId::Camera: return std::size_t{4} * 1024 * 1024;
    }
    return 0;
}

} // namespace mux

// Remonta mensagens a partir do fluxo de bytes recebido.
class FrameDecoder {
  public:
    using Handler = std::function<void(Message&&)>;

    // Consome `data` e entrega cada mensagem completa. Devolve falso em violação de protocolo;
    // o canal deve então ser encerrado, pois não há como voltar a sincronizar com segurança.
    [[nodiscard]] bool feed(BytesView data, const Handler& handler);

  private:
    // Cabeçalho de um fragmento, já conferido.
    struct Header {
        StreamId stream = StreamId::Control;
        std::uint8_t flags = 0;
        std::uint32_t generation = 0;
        std::uint32_t sequence = 0;
        std::uint64_t captureUs = 0;
        std::uint32_t fragmentSize = 0;
        std::uint32_t messageSize = 0;
    };
    // Mensagem de um fluxo que ainda chega em pedaços.
    struct Assembly {
        bool active = false;
        std::optional<std::uint32_t> last; // sequência da última mensagem iniciada
        std::uint32_t expected = 0;
        Message message;
    };

    [[nodiscard]] static std::optional<Header> parse(BytesView raw);
    [[nodiscard]] bool begin(const Header& header);
    [[nodiscard]] bool finishFragment(const Handler& handler);

    std::array<std::uint8_t, mux::kHeaderSize> headerBytes_{};
    std::size_t headerFill_ = 0;
    std::optional<Header> current_;
    std::size_t fragmentLeft_ = 0;
    std::array<Assembly, kStreamCount> assemblies_;
};

// Decide o que sai pelo cabo a cada instante. Não é seguro para threads: o dono sincroniza.
class SendScheduler {
  public:
    enum class Result : std::uint8_t {
        Queued,
        Dropped,
        // Quadros foram descartados: o codificador precisa gerar um quadro de referência.
        NeedKeyframe,
        // Um canal confiável encheu; o enlace parou de escoar e deve ser encerrado.
        Overflow,
    };

    explicit SendScheduler(const Clock& clock) : clock_(clock) {}

    // Enfileira a mensagem e numera a sequência do fluxo. `droppable` marca movimentos de toque,
    // que podem ser sacrificados sob pressão.
    Result enqueue(Message message, bool droppable = false);

    // Acrescenta a `out` o próximo fragmento, com cabeçalho. Falso quando não há nada a enviar.
    [[nodiscard]] bool next(Bytes& out);

    // Descarta o que ainda não saiu de um fluxo e aborta a mensagem parcialmente enviada.
    void discard(StreamId stream);

    // Idade da mensagem mais antiga ainda não enviada por completo.
    [[nodiscard]] Micros backlog(StreamId stream) const;
    [[nodiscard]] bool empty() const;

  private:
    // Mensagem na fila e quanto dela já saiu.
    struct Pending {
        Message message;
        Micros queuedAt{0};
        std::size_t sent = 0;
    };
    // Fila de um fluxo. `abort` diz ao outro lado que a mensagem pela metade não vai terminar.
    struct Lane {
        std::deque<Pending> queue;
        std::uint32_t nextSequence = 0;
        bool waitingKeyframe = false;
        std::optional<Message> abort;
    };

    Result enqueueVideo(Lane& lane, Message&& message);
    static void dropUnsent(Lane& lane);
    void dropExpiredAudio(Lane& lane) const;

    const Clock& clock_;
    std::array<Lane, kStreamCount> lanes_;
};

} // namespace md
