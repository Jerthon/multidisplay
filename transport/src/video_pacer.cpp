#include "md/transport/video_pacer.hpp"

#include <algorithm>
#include <utility>

namespace md {
namespace {

// Folga sobre a taxa do codificador: o quadro sai em uma fração do intervalo, sem rajada única.
constexpr double kHeadroom = 3.0;
constexpr double kMinimumBps = 30e6;
// Maior rajada de uma só vez, em bytes. Cerca de dez pacotes.
constexpr double kBurst = 12'500.0;
constexpr Micros kDeadline{250'000};
constexpr std::size_t kMaxResend = 512;
// Parte da taxa que os reenvios podem ocupar, e a reserva para uma falha curta do sinal. Em uma
// rede cheia o que falta está preso na fila; reenviar tudo só a encheria mais.
constexpr double kResendShare = 0.3;
constexpr double kResendBurst = 64'000.0;
constexpr double kMinimumResendBps = 1e6;

} // namespace

void VideoPacer::setTargetBitrate(std::uint32_t bps) {
    targetBps_ = bps;
    setPace();
}

void VideoPacer::setLinkLimit(LinkLimit limit) {
    limit_ = limit;
    setPace();
}

void VideoPacer::setPace() {
    double pace = std::max(targetBps_ * kHeadroom, kMinimumBps);
    if (limit_.bps > 0) pace = std::min<double>(pace, limit_.bps);
    bytesPerMicro_ = pace / 8e6;
    resendPerMicro_ = std::max(targetBps_ * kResendShare, kMinimumResendBps) / 8e6;
}

VideoPacer::Result VideoPacer::enqueue(Message&& frame, Micros now) {
    // A pausa para a rede esvaziar não envelhece o que espera: trocá-lo por um quadro de
    // referência, que é maior, só atrasaria mais a imagem.
    const Micros waited = now - std::max(oldest().value_or(now), limit_.drainedAt);
    if (frame.keyframe) {
        // Nada do que esperava é necessário depois de um quadro de referência.
        frames_.clear();
        waitingKeyframe_ = false;
    } else if (waitingKeyframe_) {
        return Result::Dropped;
    } else if (waited > kDeadline) {
        frames_.clear();
        waitingKeyframe_ = true;
        return Result::NeedKeyframe;
    }
    frames_.push_back({std::move(frame), now});
    return Result::Queued;
}

void VideoPacer::resend(std::span<const std::uint16_t> sequences) {
    for (const std::uint16_t sequence : sequences) {
        if (resend_.size() >= kMaxResend) return;
        if (std::ranges::find(resend_, sequence) == resend_.end()) resend_.push_back(sequence);
    }
}

void VideoPacer::refill(Micros now) {
    if (bytesPerMicro_ == 0.0) setPace();
    if (refilledAt_) {
        const auto elapsed = static_cast<double>((now - *refilledAt_).count());
        credit_ = std::min(credit_ + elapsed * bytesPerMicro_, kBurst);
        resendCredit_ = std::min(resendCredit_ + elapsed * resendPerMicro_, kResendBurst);
    } else {
        credit_ = kBurst;
        resendCredit_ = kResendBurst;
    }
    refilledAt_ = now;
}

std::optional<Bytes> VideoPacer::next(Micros now) {
    refill(now);
    if (credit_ <= 0.0) return std::nullopt;
    while (!resend_.empty()) {
        // Sem cota, o pedido se perde: quem recebe pede de novo enquanto ainda servir.
        const Bytes* packet = resendCredit_ > 0.0 ? history_.find(resend_.front()) : nullptr;
        resend_.pop_front();
        if (packet == nullptr) continue;
        credit_ -= static_cast<double>(packet->size());
        resendCredit_ -= static_cast<double>(packet->size());
        return *packet;
    }
    if (now < limit_.drainedAt) return std::nullopt;
    while (packets_.empty()) {
        if (frames_.empty()) return std::nullopt;
        // A numeração acontece só agora: um quadro descartado na fila não deixa lacuna.
        for (Bytes& packet : packetizer_.packetizeVideo(frames_.front().frame)) {
            packets_.push_back(std::move(packet));
        }
        packetsQueuedAt_ = frames_.front().queuedAt;
        stats_.longestWait = std::max(stats_.longestWait, now - packetsQueuedAt_);
        packetsCapturedAt_ = Micros{static_cast<Micros::rep>(frames_.front().frame.captureUs)};
        frames_.pop_front();
    }
    Bytes packet = std::move(packets_.front());
    packets_.pop_front();
    rtp::stampHeld(packet, now - packetsCapturedAt_);
    history_.store(packet);
    ++stats_.packets;
    credit_ -= static_cast<double>(packet.size());
    return packet;
}

std::optional<Micros> VideoPacer::waitTime(Micros now) const {
    if (idle()) return std::nullopt;
    if (!refilledAt_ || bytesPerMicro_ == 0.0) return Micros{0};
    if (resend_.empty() && now < limit_.drainedAt) return limit_.drainedAt - now;
    const double credit =
        credit_ + static_cast<double>((now - *refilledAt_).count()) * bytesPerMicro_;
    if (credit > 0.0) return Micros{0};
    return Micros{static_cast<Micros::rep>(-credit / bytesPerMicro_) + 1};
}

void VideoPacer::discard() {
    frames_.clear();
    packets_.clear();
    resend_.clear();
    waitingKeyframe_ = false;
}

std::optional<Micros> VideoPacer::oldest() const {
    if (!packets_.empty()) return packetsQueuedAt_;
    if (!frames_.empty()) return frames_.front().queuedAt;
    return std::nullopt;
}

SendStats VideoPacer::takeStats(Micros now) {
    SendStats taken = stats_;
    // Atrás de um quadro muito grande, o que ainda espera já conta.
    if (!frames_.empty()) {
        taken.longestWait = std::max(taken.longestWait, now - frames_.front().queuedAt);
    }
    stats_.longestWait = Micros{0};
    return taken;
}

Micros VideoPacer::backlog(Micros now) const {
    return std::max({limit_.drainedAt - now, now - oldest().value_or(now), Micros{0}});
}

} // namespace md
