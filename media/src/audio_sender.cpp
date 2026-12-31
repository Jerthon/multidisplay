#include "md/media/audio_sender.hpp"

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

namespace md {

AudioSender::AudioSender(AudioPurpose purpose, Sink sink)
    : encoder_(purpose), sink_(std::move(sink)),
      // Cerca de 340 ms: folga para o agendamento sem acumular atraso perceptível.
      ring_(static_cast<std::size_t>(16'384 * encoder_.channels())), thread_([this] { run(); }) {}

AudioSender::~AudioSender() {
    stopping_ = true;
    if (!signaled_.exchange(true)) wake_.release();
    thread_.join();
}

void AudioSender::setOpen(bool open) {
    open_ = open;
    if (!open) level_ = 0.0F;
}

void AudioSender::push(std::span<const float> interleaved) {
    if (!open_.load(std::memory_order_acquire)) return;
    (void)ring_.write(interleaved);
    // Sinaliza uma única vez por ciclo: o semáforo binário não pode ser liberado em dobro.
    if (!signaled_.exchange(true, std::memory_order_acq_rel)) wake_.release();
}

void AudioSender::run() {
    const auto channels = static_cast<std::size_t>(encoder_.channels());
    std::vector<float> block(kFrameSamples * channels);
    while (true) {
        wake_.acquire();
        // Uma troca, e não uma escrita: garante ver o áudio de quem encontrou o sinal ainda aceso.
        (void)signaled_.exchange(false, std::memory_order_acq_rel);
        if (stopping_) return;
        while (ring_.size() >= block.size()) {
            const std::size_t frames = ring_.size() / channels;
            const Micros captured =
                SteadyClock::instance().now() -
                Micros{static_cast<Micros::rep>(frames * 1'000'000 / kSampleRate)};
            (void)ring_.read(block);
            // Fechar no meio do caminho invalida também o que já estava na fila.
            if (!open_.load(std::memory_order_acquire)) {
                ring_.discardAll();
                break;
            }
            float peak = 0.0F;
            for (const float sample : block) peak = std::max(peak, std::abs(sample));
            level_ = std::max(peak, level_.load(std::memory_order_relaxed) * 0.9F);
            Bytes packet = encoder_.encode(block);
            if (!packet.empty()) sink_(std::move(packet), captured);
        }
    }
}

} // namespace md
