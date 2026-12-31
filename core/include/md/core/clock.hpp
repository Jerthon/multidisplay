// Relógio monotônico injetável. Toda medição de tempo passa por aqui para que os testes
// controlem o tempo em vez de esperar por ele.
#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>

namespace md {

using Micros = std::chrono::microseconds;
using Millis = std::chrono::milliseconds;

// Maior instante aceito de um par: quase nove anos ligado. O teto garante que somas e diferenças
// feitas depois com esses valores nunca estourem.
inline constexpr std::uint64_t kMaxTimestampUs = (std::uint64_t{1} << 48) - 1;

// Fonte de tempo monotônico. Nunca usar o relógio de parede: ele pode voltar no tempo.
class Clock {
  public:
    Clock() = default;
    Clock(const Clock&) = delete;
    Clock& operator=(const Clock&) = delete;
    virtual ~Clock() = default;

    [[nodiscard]] virtual Micros now() const = 0;
};

// Relógio real do sistema.
class SteadyClock final : public Clock {
  public:
    [[nodiscard]] Micros now() const override;
    // Instância compartilhada: o relógio não guarda estado.
    [[nodiscard]] static const SteadyClock& instance();
};

// Relógio que só anda quando o teste manda.
class ManualClock final : public Clock {
  public:
    explicit ManualClock(Micros start = Micros{1'000'000}) : now_(start.count()) {}

    [[nodiscard]] Micros now() const override { return Micros{now_.load()}; }
    void advance(Micros delta) { now_ += delta.count(); }

  private:
    std::atomic<Micros::rep> now_;
};

// Enquanto existir, o Windows não arredonda para dezesseis milissegundos as esperas menores que isso. Os
// outros sistemas já as cumprem.
class PreciseWaits {
  public:
    PreciseWaits();
    ~PreciseWaits();
    PreciseWaits(const PreciseWaits&) = delete;
    PreciseWaits& operator=(const PreciseWaits&) = delete;
};

} // namespace md
