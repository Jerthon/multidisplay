// Alinhamento dos relógios das duas pontas, necessário para medir latência real e sincronismo.
#pragma once

#include <cstdint>
#include <deque>
#include <optional>
#include <utility>

#include "md/core/clock.hpp"

namespace md {

// Estima a diferença e a deriva do relógio remoto a partir de trocas ping/pong. Prefere sempre as
// amostras de menor ida e volta, que são as menos distorcidas por filas da rede.
class ClockSync {
  public:
    // t0: envio local; t1: chegada remota; t2: resposta remota; t3: chegada local.
    void add(Micros t0, Micros t1, Micros t2, Micros t3);
    void reset();

    [[nodiscard]] bool ready() const { return !best_.empty(); }
    // Menor ida e volta recente.
    [[nodiscard]] Micros rtt() const;
    // Converte um instante do relógio remoto para o local.
    [[nodiscard]] std::optional<Micros> toLocal(Micros remote) const;
    // Quanto o relógio remoto corre a mais, em partes por milhão.
    [[nodiscard]] double driftPpm() const { return slope_ * 1e6; }

  private:
    // Uma ida e volta medida. As mais rápidas erram menos, e só a melhor de cada intervalo fica.
    struct Sample {
        Micros local{0};
        Micros offset{0}; // remoto menos local
        Micros rtt{0};
    };

    void refit();

    std::deque<Sample> best_; // melhor amostra de cada intervalo
    Micros windowStart_{0};
    double slope_ = 0.0;
    double base_ = 0.0; // diferença ajustada no instante de referência
    Micros origin_{0};  // instante de referência do ajuste
};

// Menor valor de uma janela deslizante.
class SlidingMinimum {
  public:
    explicit SlidingMinimum(Micros window) : window_(window) {}
    void add(Micros at, std::int64_t value);
    [[nodiscard]] std::int64_t value() const { return entries_.front().second; }

  private:
    Micros window_;
    std::deque<std::pair<Micros, std::int64_t>> entries_; // instante e valor, em ordem crescente
};

// Mede a fila que se formou no caminho. Compara o trânsito de agora com o menor dos últimos
// segundos, então dispensa relógios alinhados. Como no CoDel (RFC 8289), vale o menor valor de uma
// janela curta: um soluço que se desfaz sozinho não é fila.
class QueueDelayEstimator {
  public:
    void add(Micros sentRemote, Micros receivedLocal);
    // Zero quando faltam medidas recentes: tela parada não é rede congestionada.
    [[nodiscard]] Micros current(Micros now) const;

  private:
    SlidingMinimum base_{Micros{10'000'000}};
    SlidingMinimum recent_{Micros{70'000}}; // dois quadros ou mais, mesmo a 30 fps
    std::optional<Micros> updatedAt_;
};

} // namespace md
