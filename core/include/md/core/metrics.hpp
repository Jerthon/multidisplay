// Métricas da sessão, mantidas somente em memória. A estrutura só aceita números e enumerações:
// não há onde guardar nomes, endereços ou conteúdo, então a exportação é segura por construção.
#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

#include "md/core/clock.hpp"
#include "md/core/types.hpp"

namespace md {

// Resumo de uma janela de medidas.
struct Percentiles {
    double p50 = 0.0;
    double p95 = 0.0;
    double max = 0.0;
    std::size_t samples = 0;
};

// Janela das últimas amostras de uma grandeza. Os percentis são exatos dentro da janela.
class SampleWindow {
  public:
    explicit SampleWindow(std::size_t capacity = 1024);

    void add(double value);
    void reset();
    [[nodiscard]] Percentiles percentiles() const;

  private:
    mutable std::mutex mutex_;
    std::vector<double> values_;
    std::size_t capacity_;
    std::size_t next_ = 0;
};

// Contagem de eventos por segundo em uma janela deslizante curta.
class RateMeter {
  public:
    void add(Micros now, double amount = 1.0);
    [[nodiscard]] double perSecond(Micros now) const;

  private:
    static constexpr std::size_t kSlots = 10;
    static constexpr Micros kSlot{100'000};

    [[nodiscard]] static std::int64_t slotOf(Micros now) { return now / kSlot; }

    mutable std::mutex mutex_;
    std::array<double, kSlots> amounts_{};
    std::array<std::int64_t, kSlots> stamps_{};
};

// Medições de um fluxo de mídia ou de eventos.
struct StreamMetrics {
    std::atomic<std::uint64_t> units{0};
    std::atomic<std::uint64_t> bytes{0};
    std::atomic<std::uint64_t> dropped{0};
    std::atomic<std::uint64_t> lost{0};
    RateMeter unitRate;
    RateMeter byteRate;
    SampleWindow latencyMs;
    SampleWindow intervalMs;
    SampleWindow queueMs;
    SampleWindow processMs;
};

// Medidas da sessão em curso. Nenhuma identifica pessoa ou conteúdo.
struct SessionMetrics {
    std::array<StreamMetrics, kStreamCount> streams;
    SampleWindow rttMs;

    [[nodiscard]] StreamMetrics& of(StreamId stream) { return streams[index(stream)]; }
    [[nodiscard]] const StreamMetrics& of(StreamId stream) const { return streams[index(stream)]; }
};

// Situação técnica que acompanha a exportação.
struct MetricsContext {
    std::string_view version;
    Role role = Role::Host;
    RouteKind route = RouteKind::Usb;
    QualityProfile profile = QualityProfile::Automatic;
    Size display;
    Size video;
    std::string_view encoder;
    std::array<FeatureState, kFeatureCount> features{};
};

// Gera o relatório JSON que a pessoa pode exportar por ação explícita (RF16).
[[nodiscard]] std::string exportMetrics(const SessionMetrics& metrics,
                                        const MetricsContext& context, Micros now);

} // namespace md
