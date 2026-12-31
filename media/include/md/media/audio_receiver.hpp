// Recepção de áudio ao vivo: ordena pacotes, absorve oscilações da rede, disfarça perdas e segue
// o relógio de quem reproduz. O mesmo código toca o som do PC no aparelho e entrega a voz do
// aparelho ao microfone virtual do PC.
#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "md/core/clock.hpp"
#include "md/core/mux.hpp"
#include "md/media/drift_resampler.hpp"
#include "md/media/opus_codec.hpp"
#include "md/media/spsc_ring.hpp"

namespace md {

// push() é chamado por uma thread de rede por vez; pull(), pela thread de áudio em tempo real, que
// não espera por travas nem aloca memória. Os demais métodos servem a qualquer thread.
class AudioReceiver {
  public:
    explicit AudioReceiver(int channels);

    void push(const Message& message, Micros now);
    // Preenche sempre todo o `out`. Devolve falso quando só havia silêncio a entregar.
    bool pull(std::span<float> out, Micros now);
    // Descarta tudo o que já chegou. Usado ao silenciar, para nada antigo ser ouvido depois.
    void flush() { flushRequested_.store(true, std::memory_order_release); }

    // Situação da reprodução, para as métricas.
    struct Stats {
        std::uint64_t concealed = 0;        // blocos perdidos ou atrasados que foram disfarçados
        std::uint64_t late = 0;             // pacotes que chegaram depois da hora
        double levelMs = 0.0;               // áudio em espera
        double targetMs = 0.0;              // espera desejada para a oscilação atual
        std::uint64_t playingCaptureUs = 0; // captura do bloco atual, no relógio do par
    };
    [[nodiscard]] Stats stats() const;

  private:
    // Um pacote como chegou. Tamanho fixo, para a thread de som nunca pedir memória.
    struct Packet {
        std::uint32_t sequence = 0;
        std::uint16_t size = 0;
        Micros arrival{0};
        std::uint64_t captureUs = 0;
        std::array<std::uint8_t, kMaxOpusPacket> data{};
    };
    // Lugar de um pacote na espera, escolhido pelo número de sequência.
    struct Entry {
        bool valid = false;
        Packet packet;
    };

    static constexpr std::uint32_t kEntries = 64;

    // Quanto um pacote demorou, em milissegundos, além do mais rápido dos últimos segundos.
    double lateness(std::uint32_t sequence, Micros now);
    void ingest(Micros now);
    bool nextBlock();
    bool decodeNext();
    void restart();
    void updateRatio();
    [[nodiscard]] Entry& entry(std::uint32_t sequence) { return entries_[sequence % kEntries]; }
    [[nodiscard]] std::int32_t buffered() const {
        return static_cast<std::int32_t>(highest_ - next_) + 1;
    }

    // Lado da rede.
    SpscRing<Packet> incoming_{kEntries};
    std::optional<Micros> fastest_; // menor trânsito da janela atual
    Micros previousFastest_{0};     // e o da janela anterior
    int referencePackets_ = 0;
    double jitterPeakMs_ = 0.0;
    std::atomic<double> targetMs_;

    // Lado do tempo real.
    OpusFrameDecoder decoder_;
    DriftResampler resampler_;
    std::vector<Entry> entries_ = std::vector<Entry>(kEntries);
    std::vector<float> block_;
    Packet scratch_;
    std::uint32_t next_ = 0;
    std::uint32_t highest_ = 0;
    bool any_ = false;
    bool playing_ = false;
    int starvedBlocks_ = 0;
    double smoothedLevelMs_ = 0.0;
    double ratio_ = 1.0;

    std::atomic<bool> flushRequested_{false};
    std::atomic<std::uint64_t> concealed_{0};
    std::atomic<std::uint64_t> late_{0};
    std::atomic<double> levelMs_{0.0};
    std::atomic<std::uint64_t> playingCaptureUs_{0};
};

} // namespace md
