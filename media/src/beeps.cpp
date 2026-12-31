#include "md/media/beeps.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

#include "md/media/opus_codec.hpp"

namespace md {

// Cada bipe dura 300 ms e começa e termina em rampa, para não estalar.
float beepAt(std::size_t position) {
    constexpr std::size_t kBeep = kSampleRate * 3 / 10;
    constexpr std::size_t kPeriod = kSampleRate / 2;
    constexpr float kRamp = 480.0F;
    const std::size_t inside = position % kPeriod;
    if (position / kPeriod >= 2 || inside >= kBeep) return 0.0F;
    const auto edge = static_cast<float>(std::min(inside, kBeep - inside));
    const double pitch = position < kPeriod ? 660.0 : 880.0;
    const double angle = 2 * std::numbers::pi * pitch * static_cast<double>(inside) / kSampleRate;
    return 0.25F * std::min(1.0F, edge / kRamp) * static_cast<float>(std::sin(angle));
}

} // namespace md
