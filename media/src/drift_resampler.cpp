#include "md/media/drift_resampler.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <span>

namespace md {

const std::vector<float>& DriftResampler::kernel() {
    // Sinc com janela de Blackman, tabelada por fase. A fase extra permite interpolar a última.
    static const std::vector<float> table = [] {
        constexpr int kCenter = kTaps / 2 - 1;
        std::vector<float> values(static_cast<std::size_t>(kPhases + 1) * kTaps);
        for (int phase = 0; phase <= kPhases; ++phase) {
            const auto row =
                std::span(values).subspan(static_cast<std::size_t>(phase) * kTaps, kTaps);
            const double fraction = static_cast<double>(phase) / kPhases;
            double sum = 0.0;
            for (int tap = 0; tap < kTaps; ++tap) {
                const double x = tap - kCenter - fraction;
                const double sinc = std::abs(x) < 1e-9
                                        ? 1.0
                                        : std::sin(std::numbers::pi * x) / (std::numbers::pi * x);
                const double w = (x + kTaps / 2.0) / kTaps;
                const double window = 0.42 - 0.5 * std::cos(2 * std::numbers::pi * w) +
                                      0.08 * std::cos(4 * std::numbers::pi * w);
                const double value = sinc * window;
                row[static_cast<std::size_t>(tap)] = static_cast<float>(value);
                sum += value;
            }
            // Ganho unitário em cada fase, para o volume não ondular com a posição.
            for (float& value : row) value /= static_cast<float>(sum);
        }
        return values;
    }();
    return table;
}

DriftResampler::DriftResampler(int channels) : channels_(static_cast<std::size_t>(channels)) {
    (void)kernel(); // calcula fora da thread de tempo real
    history_.reserve(8192 * channels_);
    reset();
}

void DriftResampler::reset() {
    history_.assign((kTaps - 1) * channels_, 0.0F);
    position_ = 0.0;
}

double DriftResampler::pending() const {
    const std::size_t frames = history_.size() / channels_;
    return std::max(0.0, static_cast<double>(frames) - (kTaps - 1) - position_);
}

void DriftResampler::push(std::span<const float> interleaved) {
    // Remove o que já foi consumido, preservando o contexto do filtro.
    const auto consumed = static_cast<std::size_t>(position_);
    history_.erase(history_.begin(),
                   history_.begin() + static_cast<std::ptrdiff_t>(consumed * channels_));
    position_ -= static_cast<double>(consumed);
    history_.insert(history_.end(), interleaved.begin(), interleaved.end());
}

// Mistura as duas fases vizinhas do filtro: a posição quase nunca cai bem em cima de uma.
std::size_t DriftResampler::pull(std::span<float> out, double ratio) {
    const std::vector<float>& table = kernel();
    const std::size_t wanted = out.size() / channels_;
    const std::size_t available = history_.size() / channels_;
    std::size_t produced = 0;
    for (; produced < wanted; ++produced) {
        const auto base = static_cast<std::size_t>(position_);
        if (base + kTaps > available) break;
        const double scaled = (position_ - static_cast<double>(base)) * kPhases;
        const auto phase = static_cast<std::size_t>(scaled);
        const auto blend = static_cast<float>(scaled - static_cast<double>(phase));
        const float* low = &table[phase * kTaps];
        const float* high = low + kTaps;
        for (std::size_t channel = 0; channel < channels_; ++channel) {
            const float* input = &history_[base * channels_ + channel];
            float sum = 0.0F;
            for (std::size_t tap = 0; tap < kTaps; ++tap) {
                const float weight = low[tap] + (high[tap] - low[tap]) * blend;
                sum += weight * input[tap * channels_];
            }
            out[produced * channels_ + channel] = sum;
        }
        position_ += ratio;
    }
    return produced;
}

} // namespace md
