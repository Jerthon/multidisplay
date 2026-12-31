#include "md/core/clock_sync.hpp"

#include <algorithm>
#include <cmath>

namespace md {
namespace {

constexpr Micros kInterval{2'000'000};
constexpr std::size_t kIntervals = 30;
// Com poucos intervalos, o ruído da rede pareceria deriva.
constexpr std::size_t kMinimumForDrift = 8;
// Cristais de consumo ficam bem abaixo disto. Além do limite, é erro de medição.
constexpr double kMaxDrift = 500e-6;

// Por quanto tempo a última medida de fila ainda diz algo.
constexpr Micros kQueueFreshness{500'000};

} // namespace

void ClockSync::add(Micros t0, Micros t1, Micros t2, Micros t3) {
    const Micros rtt = (t3 - t0) - (t2 - t1);
    // Amostras impossíveis indicam um par com relógio quebrado ou dados forjados.
    if (rtt < Micros{0} || t3 < t0 || t2 < t1) return;
    const Sample sample{t3, ((t1 - t0) + (t2 - t3)) / 2, rtt};

    if (best_.empty() || t3 - windowStart_ >= kInterval) {
        best_.push_back(sample);
        windowStart_ = t3;
        if (best_.size() > kIntervals) best_.pop_front();
    } else if (rtt <= best_.back().rtt) {
        best_.back() = sample;
    } else {
        return;
    }
    refit();
}

void ClockSync::reset() {
    best_.clear();
    slope_ = 0.0;
    base_ = 0.0;
}

Micros ClockSync::rtt() const {
    if (best_.empty()) return Micros{0};
    const std::size_t recent = std::min<std::size_t>(best_.size(), 5);
    Micros lowest = best_.back().rtt;
    for (std::size_t i = best_.size() - recent; i < best_.size(); ++i) {
        lowest = std::min(lowest, best_[i].rtt);
    }
    return lowest;
}

void ClockSync::refit() {
    origin_ = best_.back().local;
    if (best_.size() < kMinimumForDrift) {
        const auto lowest = std::ranges::min_element(
            best_, [](const Sample& a, const Sample& b) { return a.rtt < b.rtt; });
        slope_ = 0.0;
        base_ = static_cast<double>(lowest->offset.count());
        return;
    }
    // Reta por mínimos quadrados sobre a diferença ao longo do tempo.
    double sumX = 0.0;
    double sumY = 0.0;
    double sumXX = 0.0;
    double sumXY = 0.0;
    const double y0 = static_cast<double>(best_.back().offset.count());
    for (const Sample& sample : best_) {
        const double x = static_cast<double>((sample.local - origin_).count());
        const double y = static_cast<double>(sample.offset.count()) - y0;
        sumX += x;
        sumY += y;
        sumXX += x * x;
        sumXY += x * y;
    }
    const double n = static_cast<double>(best_.size());
    const double denominator = n * sumXX - sumX * sumX;
    slope_ = denominator > 0.0
                 ? std::clamp((n * sumXY - sumX * sumY) / denominator, -kMaxDrift, kMaxDrift)
                 : 0.0;
    base_ = y0 + (sumY - slope_ * sumX) / n;
}

std::optional<Micros> ClockSync::toLocal(Micros remote) const {
    if (!ready()) return std::nullopt;
    // Resolve remoto = local + base + inclinação * (local - origem) para o local.
    const double relative =
        (static_cast<double>((remote - origin_).count()) - base_) / (1.0 + slope_);
    return origin_ + Micros{static_cast<Micros::rep>(relative)};
}

void SlidingMinimum::add(Micros at, std::int64_t value) {
    while (!entries_.empty() && at - entries_.front().first > window_) entries_.pop_front();
    while (!entries_.empty() && entries_.back().second >= value) entries_.pop_back();
    entries_.emplace_back(at, value);
}

void QueueDelayEstimator::add(Micros sentRemote, Micros receivedLocal) {
    const Micros transit = receivedLocal - sentRemote;
    base_.add(receivedLocal, transit.count());
    recent_.add(receivedLocal, transit.count());
    updatedAt_ = receivedLocal;
}

Micros QueueDelayEstimator::current(Micros now) const {
    if (!updatedAt_ || now - *updatedAt_ > kQueueFreshness) return Micros{0};
    return Micros{recent_.value() - base_.value()};
}

} // namespace md
