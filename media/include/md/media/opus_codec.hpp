// Opus com gerenciamento automático de recursos e parâmetros próprios para conversa e reprodução.
#pragma once

#include <cstdint>
#include <memory>
#include <span>

#include "md/core/bytes.hpp"

struct OpusEncoder;
struct OpusDecoder;

namespace md {

inline constexpr int kSampleRate = 48'000;
// Blocos de 10 ms: metade do atraso do valor usual, com custo de rede desprezível em rede local.
inline constexpr int kFrameSamples = kSampleRate / 100;
// Maior pacote que o Opus produz para um único quadro.
inline constexpr std::size_t kMaxOpusPacket = 1275;

// A reprodução preserva a música; a voz leva junto uma cópia reduzida do bloco anterior.
enum class AudioPurpose : std::uint8_t { Playback, Voice };

// Codifica um bloco por vez.
class OpusFrameEncoder {
  public:
    explicit OpusFrameEncoder(AudioPurpose purpose);

    [[nodiscard]] bool valid() const { return encoder_ != nullptr; }
    [[nodiscard]] int channels() const { return channels_; }
    // Codifica exatamente um bloco de kFrameSamples por canal. Vazio em caso de falha.
    [[nodiscard]] Bytes encode(std::span<const float> interleaved);

  private:
    struct Deleter {
        void operator()(OpusEncoder* encoder) const;
    };
    int channels_;
    std::unique_ptr<OpusEncoder, Deleter> encoder_;
};

// Decodifica um bloco por vez e cobre os que se perderam.
class OpusFrameDecoder {
  public:
    explicit OpusFrameDecoder(int channels);

    [[nodiscard]] bool valid() const { return decoder_ != nullptr; }
    [[nodiscard]] int channels() const { return channels_; }
    // Decodifica um bloco em `out`. Falso quando o pacote é inválido.
    bool decode(BytesView packet, std::span<float> out);
    // Recupera o bloco anterior a `next`, que carrega uma cópia reduzida dele quando é voz.
    bool recover(BytesView next, std::span<float> out);
    // Disfarça um bloco perdido a partir do som anterior.
    bool conceal(std::span<float> out);
    void reset();

  private:
    struct Deleter {
        void operator()(OpusDecoder* decoder) const;
    };
    int channels_;
    std::unique_ptr<OpusDecoder, Deleter> decoder_;
};

} // namespace md
