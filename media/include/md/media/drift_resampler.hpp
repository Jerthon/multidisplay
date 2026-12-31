// Reamostrador para razões muito próximas de 1. Compensa a diferença entre o relógio de quem
// captura e o de quem reproduz, que de outra forma esvaziaria ou encheria o buffer aos poucos.
#pragma once

#include <cstddef>
#include <span>
#include <vector>

namespace md {

class DriftResampler {
  public:
    explicit DriftResampler(int channels);

    // Entrega um bloco de entrada. Cabe um por vez: chamar quando pull() devolver menos que o
    // pedido.
    void push(std::span<const float> interleaved);
    // Produz até encher `out`, consumindo `ratio` amostras de entrada por amostra de saída.
    // Devolve quantas amostras por canal foram escritas.
    std::size_t pull(std::span<float> out, double ratio);
    // Entrada ainda não consumida, em amostras por canal.
    [[nodiscard]] double pending() const;
    void reset();

  private:
    static constexpr int kTaps = 16;
    static constexpr int kPhases = 256;

    [[nodiscard]] static const std::vector<float>& kernel();

    std::size_t channels_;
    std::vector<float> history_; // entrada intercalada, com kTaps - 1 amostras de contexto
    double position_ = 0.0;
};

} // namespace md
