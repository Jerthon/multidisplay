#include "md/core/clock.hpp"

#ifdef _WIN32
#include <windows.h>
#include <mmsystem.h>
#endif

namespace md {

Micros SteadyClock::now() const {
#ifdef _WIN32
    // No MinGW, o steady_clock da biblioteca padrão é o relógio de parede, que pode voltar no tempo.
    static const LONGLONG second = [] {
        LARGE_INTEGER frequency{};
        ::QueryPerformanceFrequency(&frequency);
        return frequency.QuadPart;
    }();
    LARGE_INTEGER ticks{};
    ::QueryPerformanceCounter(&ticks);
    // Em duas partes: multiplicar tudo de uma vez estouraria depois de alguns dias ligado.
    return Micros{ticks.QuadPart / second * 1'000'000 +
                  ticks.QuadPart % second * 1'000'000 / second};
#else
    return std::chrono::duration_cast<Micros>(std::chrono::steady_clock::now().time_since_epoch());
#endif
}

const SteadyClock& SteadyClock::instance() {
    static const SteadyClock clock;
    return clock;
}

#ifdef _WIN32
PreciseWaits::PreciseWaits() {
    ::timeBeginPeriod(1);
}
PreciseWaits::~PreciseWaits() {
    ::timeEndPeriod(1);
}
#else
PreciseWaits::PreciseWaits() = default;
PreciseWaits::~PreciseWaits() = default;
#endif

} // namespace md
