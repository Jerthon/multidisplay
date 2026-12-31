// Contas feitas só quando alguém pergunta: medir não pode pesar no caminho da mídia.
#include "md/core/metrics.hpp"

#include <algorithm>
#include <cmath>

#include <nlohmann/json.hpp>

namespace md {
namespace {

nlohmann::json toJson(const SampleWindow& window) {
    const Percentiles p = window.percentiles();
    const auto round = [](double value) { return std::round(value * 100.0) / 100.0; };
    return {{"p50", round(p.p50)},
            {"p95", round(p.p95)},
            {"max", round(p.max)},
            {"samples", p.samples}};
}

} // namespace

SampleWindow::SampleWindow(std::size_t capacity) : capacity_(std::max<std::size_t>(capacity, 1)) {
    values_.reserve(capacity_);
}

void SampleWindow::add(double value) {
    if (!std::isfinite(value)) return;
    const std::lock_guard lock(mutex_);
    if (values_.size() < capacity_) {
        values_.push_back(value);
    } else {
        values_[next_] = value;
    }
    next_ = (next_ + 1) % capacity_;
}

void SampleWindow::reset() {
    const std::lock_guard lock(mutex_);
    values_.clear();
    next_ = 0;
}

Percentiles SampleWindow::percentiles() const {
    std::vector<double> sorted;
    {
        const std::lock_guard lock(mutex_);
        sorted = values_;
    }
    if (sorted.empty()) return {};
    std::ranges::sort(sorted);
    // Posto mais próximo: o p95 é um valor observado, nunca uma interpolação otimista.
    const auto rank = [&sorted](double q) {
        const auto position =
            static_cast<std::size_t>(std::ceil(q * static_cast<double>(sorted.size())));
        return sorted[std::clamp<std::size_t>(position, 1, sorted.size()) - 1];
    };
    return {rank(0.50), rank(0.95), sorted.back(), sorted.size()};
}

void RateMeter::add(Micros now, double amount) {
    const std::int64_t slot = slotOf(now);
    const auto position = static_cast<std::size_t>(slot % static_cast<std::int64_t>(kSlots));
    const std::lock_guard lock(mutex_);
    if (stamps_[position] != slot) {
        stamps_[position] = slot;
        amounts_[position] = 0.0;
    }
    amounts_[position] += amount;
}

double RateMeter::perSecond(Micros now) const {
    const std::int64_t slot = slotOf(now);
    const std::lock_guard lock(mutex_);
    double total = 0.0;
    for (std::size_t i = 0; i < kSlots; ++i) {
        // A fatia em andamento fica de fora por estar incompleta.
        if (stamps_[i] < slot && stamps_[i] >= slot - static_cast<std::int64_t>(kSlots) + 1) {
            total += amounts_[i];
        }
    }
    return total / static_cast<double>(kSlots - 1) * 10.0;
}

std::string exportMetrics(const SessionMetrics& metrics, const MetricsContext& context,
                          Micros now) {
    using Json = nlohmann::ordered_json;
    Json root;
    root["version"] = context.version;
    root["role"] = context.role == Role::Host ? "host" : "device";
    root["route"] = toString(context.route);
    root["profile"] = toString(context.profile);
    root["display"] = {{"width", context.display.width}, {"height", context.display.height}};
    root["video"] = {{"width", context.video.width}, {"height", context.video.height}};
    root["encoder"] = context.encoder;
    root["rtt_ms"] = toJson(metrics.rttMs);
    for (const Feature feature : kAllFeatures) {
        root["features"][std::string(toString(feature))] =
            toString(context.features[index(feature)]);
    }
    for (std::size_t i = 0; i < kStreamCount; ++i) {
        const StreamMetrics& stream = metrics.streams[i];
        root["streams"][std::string(toString(static_cast<StreamId>(i)))] = {
            {"units", stream.units.load()},
            {"bytes", stream.bytes.load()},
            {"dropped", stream.dropped.load()},
            {"lost", stream.lost.load()},
            {"units_per_second", std::round(stream.unitRate.perSecond(now) * 10.0) / 10.0},
            {"bits_per_second", std::round(stream.byteRate.perSecond(now) * 8.0)},
            {"latency_ms", toJson(stream.latencyMs)},
            {"interval_ms", toJson(stream.intervalMs)},
            {"queue_ms", toJson(stream.queueMs)},
            {"process_ms", toJson(stream.processMs)},
        };
    }
    return root.dump(2);
}

} // namespace md
