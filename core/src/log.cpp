#include "md/core/log.hpp"

#include <atomic>
#include <cstdio>
#include <memory>
#include <mutex>

namespace md::log {
namespace {

std::atomic<int> gLevel{static_cast<int>(Level::Info)};
std::mutex gMutex;

// Guardado fora da ordem de destruição estática, pois threads podem registrar no encerramento.
Sink& sinkSlot() {
    static auto* sink = new Sink();
    return *sink;
}

const char* label(Level level) {
    switch (level) {
    case Level::Debug: return "depuração";
    case Level::Info: return "info";
    case Level::Warn: return "aviso";
    case Level::Error: return "erro";
    }
    return "?";
}

} // namespace

void setSink(Sink sink) {
    const std::lock_guard lock(gMutex);
    sinkSlot() = std::move(sink);
}

void setLevel(Level level) {
    gLevel = static_cast<int>(level);
}

bool enabled(Level level) {
    return static_cast<int>(level) >= gLevel.load(std::memory_order_relaxed);
}

void write(Level level, std::string_view component, std::string_view message) {
    if (!enabled(level)) return;
    const std::lock_guard lock(gMutex);
    if (const Sink& sink = sinkSlot()) {
        sink(level, component, message);
        return;
    }
    std::fprintf(stderr, "[%s] %.*s: %.*s\n", label(level), static_cast<int>(component.size()),
                 component.data(), static_cast<int>(message.size()), message.data());
}

} // namespace md::log
