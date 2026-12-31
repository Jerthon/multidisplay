// Envio de áudio: recebe amostras de uma thread em tempo real e codifica em outra.
#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <semaphore>
#include <span>
#include <thread>

#include "md/core/bytes.hpp"
#include "md/core/clock.hpp"
#include "md/media/opus_codec.hpp"
#include "md/media/spsc_ring.hpp"

namespace md {

class AudioSender {
  public:
    // Recebe cada pacote pronto e o instante em que o primeiro som dele foi capturado.
    using Sink = std::function<void(Bytes&& packet, Micros captured)>;

    AudioSender(AudioPurpose purpose, Sink sink);
    ~AudioSender();
    AudioSender(const AudioSender&) = delete;
    AudioSender& operator=(const AudioSender&) = delete;

    // Thread de captura. Não bloqueia nem aloca; descarta o excesso se o codificador atrasar.
    void push(std::span<const float> interleaved);
    // Fechado, descarta o que chega e o que já estava na fila.
    void setOpen(bool open);

    [[nodiscard]] int channels() const { return encoder_.channels(); }
    // Pico recente entre 0 e 1, para o medidor da interface.
    [[nodiscard]] float level() const { return level_.load(std::memory_order_relaxed); }

  private:
    void run();

    OpusFrameEncoder encoder_;
    Sink sink_;
    SpscRing<float> ring_;
    std::binary_semaphore wake_{0};
    std::atomic<bool> signaled_{false};
    std::atomic<bool> open_{false};
    std::atomic<bool> stopping_{false};
    std::atomic<float> level_{0.0F};
    std::thread thread_;
};

} // namespace md
