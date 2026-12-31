#include "md/media/audio_receiver.hpp"

#include <algorithm>
#include <utility>

namespace md {
namespace {

constexpr Micros kBlock{10'000};
constexpr double kBlockMs = 10.0;
constexpr double kMinTargetMs = 20.0;
constexpr double kMaxTargetMs = 120.0;
// Excesso que não vale a pena escoar devagar: pula direto para o ponto certo.
constexpr double kSkipExcessMs = 150.0;
// Atraso que nenhuma espera cobriria: o programa parou de tocar e voltou.
constexpr Micros kPause{200'000};
// A referência do pacote mais rápido vale de 1 a 2 s. Uma janela longa tomaria por oscilação um
// relógio diferente ou um computador sobrecarregado, que produz menos áudio do que o tempo pede.
constexpr int kReferencePackets = 100;
// Por pacote: um atraso raro ainda conta pela metade dez segundos depois.
constexpr double kPeakDecay = 0.9993;
// Pacote parado há mais tempo que isto é de antes de alguém abrir o dispositivo.
constexpr Micros kStale{400'000};
// Depois de tanto disfarce sem dados novos, silêncio soa melhor.
constexpr int kMaxStarvedBlocks = 8;

} // namespace

AudioReceiver::AudioReceiver(int channels)
    : targetMs_(kMinTargetMs), decoder_(channels), resampler_(channels),
      block_(static_cast<std::size_t>(kFrameSamples * channels)) {}

void AudioReceiver::push(const Message& message, Micros now) {
    if (message.payload.empty() || message.payload.size() > kMaxOpusPacket) return;
    Packet packet;
    packet.sequence = message.sequence;
    packet.size = static_cast<std::uint16_t>(message.payload.size());
    packet.arrival = now;
    packet.captureUs = message.captureUs;
    std::ranges::copy(message.payload, packet.data.begin());

    jitterPeakMs_ = std::max(lateness(message.sequence, now), jitterPeakMs_ * kPeakDecay);
    targetMs_.store(std::clamp(kBlockMs + jitterPeakMs_ * 1.2, kMinTargetMs, kMaxTargetMs),
                    std::memory_order_relaxed);

    // Com o anel cheio ninguém está ouvindo; perder aqui é inofensivo.
    (void)incoming_.write(std::span<const Packet>(&packet, 1));
}

double AudioReceiver::lateness(std::uint32_t sequence, Micros now) {
    // Medido contra o ritmo do próprio áudio, em que cada pacote vale um bloco. A marca de captura
    // esconderia as rajadas: quem captura atrasado também carimba atrasado.
    const Micros transit = now - kBlock * static_cast<Micros::rep>(sequence);
    if (!fastest_ || transit - std::min(*fastest_, previousFastest_) > kPause) {
        fastest_ = transit;
        previousFastest_ = transit;
        referencePackets_ = 0;
    } else if (++referencePackets_ > kReferencePackets) {
        previousFastest_ = *std::exchange(fastest_, transit);
        referencePackets_ = 0;
    }
    fastest_ = std::min(*fastest_, transit);
    return static_cast<double>((transit - std::min(*fastest_, previousFastest_)).count()) / 1000.0;
}

void AudioReceiver::restart() {
    for (Entry& item : entries_) item.valid = false;
    any_ = false;
    playing_ = false;
    starvedBlocks_ = 0;
    ratio_ = 1.0;
    decoder_.reset();
    resampler_.reset();
}

void AudioReceiver::ingest(Micros now) {
    while (incoming_.read(std::span<Packet>(&scratch_, 1)) == 1) {
        if (now - scratch_.arrival > kStale) continue;
        const std::uint32_t sequence = scratch_.sequence;
        if (any_) {
            const auto ahead = static_cast<std::int32_t>(sequence - next_);
            if (playing_ && ahead < 0 && ahead > -static_cast<std::int32_t>(kEntries)) {
                late_.fetch_add(1, std::memory_order_relaxed);
                continue;
            }
            // Longe demais do esperado: o remetente recomeçou a contagem.
            if (ahead >= static_cast<std::int32_t>(kEntries) ||
                ahead <= -static_cast<std::int32_t>(kEntries)) {
                restart();
            }
        }
        if (!any_) {
            any_ = true;
            next_ = sequence;
            highest_ = sequence;
        }
        if (!playing_ && static_cast<std::int32_t>(sequence - next_) < 0) next_ = sequence;
        if (static_cast<std::int32_t>(sequence - highest_) > 0) highest_ = sequence;
        entry(sequence).packet = scratch_;
        entry(sequence).valid = true;
    }
}

void AudioReceiver::updateRatio() {
    const double target = targetMs_.load(std::memory_order_relaxed);
    const double level =
        std::max(buffered(), 0) * kBlockMs + resampler_.pending() * 1000.0 / kSampleRate;
    smoothedLevelMs_ += (level - smoothedLevelMs_) * 0.05;
    levelMs_.store(level, std::memory_order_relaxed);
    // Até 1 ou 2% de velocidade passa despercebido e escoa o excesso em poucos segundos.
    ratio_ = 1.0 + std::clamp((smoothedLevelMs_ - target) * 0.00025, -0.01, 0.02);

    if (level > target + kSkipExcessMs) {
        const auto keep = static_cast<std::uint32_t>(target / kBlockMs) + 1;
        while (static_cast<std::uint32_t>(buffered()) > keep) entry(next_++).valid = false;
        smoothedLevelMs_ = target;
    }
}

bool AudioReceiver::decodeNext() {
    Entry& current = entry(next_);
    if (current.valid && current.packet.sequence == next_) {
        const BytesView data(current.packet.data.data(), current.packet.size);
        playingCaptureUs_.store(current.packet.captureUs, std::memory_order_relaxed);
        const bool decoded = decoder_.decode(data, block_);
        current.valid = false;
        ++next_;
        starvedBlocks_ = 0;
        return decoded || decoder_.conceal(block_);
    }
    concealed_.fetch_add(1, std::memory_order_relaxed);
    if (buffered() > 1) {
        // Lacuna com pacotes à frente: a voz pode ser recuperada do pacote seguinte.
        const Entry& following = entry(next_ + 1);
        ++next_;
        starvedBlocks_ = 0;
        if (decoder_.channels() == 1 && following.valid && following.packet.sequence == next_) {
            const BytesView data(following.packet.data.data(), following.packet.size);
            if (decoder_.recover(data, block_)) return true;
        }
        return decoder_.conceal(block_);
    }
    // Nada chegou ainda. Disfarça sem avançar: o pacote atrasado continua útil, e a espera
    // cresce sozinha até cobrir a oscilação.
    if (++starvedBlocks_ > kMaxStarvedBlocks) {
        restart();
        return false;
    }
    return decoder_.conceal(block_);
}

// Só começa com a espera completa. Dali em diante o nível se mantém pela velocidade, sem cortes.
bool AudioReceiver::nextBlock() {
    bool audible = false;
    if (!playing_ && any_ && buffered() * kBlockMs >= targetMs_.load(std::memory_order_relaxed)) {
        playing_ = true;
        smoothedLevelMs_ = buffered() * kBlockMs;
    }
    if (playing_) {
        updateRatio();
        audible = decodeNext();
    }
    if (!audible) std::ranges::fill(block_, 0.0F);
    resampler_.push(block_);
    return audible;
}

// Roda na thread de som do sistema: sempre preenche o que foi pedido, com silêncio se faltar.
bool AudioReceiver::pull(std::span<float> out, Micros now) {
    if (flushRequested_.exchange(false, std::memory_order_acq_rel)) {
        incoming_.discardAll();
        restart();
    }
    ingest(now);
    const auto channels = static_cast<std::size_t>(decoder_.channels());
    std::size_t done = 0;
    bool audible = playing_;
    while (done * channels < out.size()) {
        done += resampler_.pull(out.subspan(done * channels), ratio_);
        if (done * channels < out.size()) audible = nextBlock() || audible;
    }
    return audible;
}

AudioReceiver::Stats AudioReceiver::stats() const {
    return {concealed_.load(std::memory_order_relaxed), late_.load(std::memory_order_relaxed),
            levelMs_.load(std::memory_order_relaxed), targetMs_.load(std::memory_order_relaxed),
            playingCaptureUs_.load(std::memory_order_relaxed)};
}

} // namespace md
