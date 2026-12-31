// Rede simulada para os ensaios em uma máquina só: vazão, atraso e perda entre o computador e o
// aparelho, sem privilégio nem mudança no sistema. O programa de ensaio é ligado com
// `-Wl,--wrap=sendto`, que traz para cá todo pacote que o WebRTC manda.
#pragma once

#include <cstdint>

#include "md/core/clock.hpp"

namespace md::test {

// O computador atende neste endereço e o aparelho sai por 127.0.0.1: o destino diz o sentido.
inline constexpr const char* kHostAddress = "127.0.0.2";

struct NetworkConditions {
    double toDeviceMbps = 0;
    double toHostMbps = 0;
    Micros delay{0};  // em cada sentido
    Micros jitter{0}; // quanto o atraso varia, sem trocar a ordem dos pacotes
    double loss = 0;
};

// O pior que a seção 10.1 do PRD aceita na rede de homologação: 50 e 10 Mb/s, ida e volta com p95
// de 10 ms e perda de 0,1%.
inline constexpr NetworkConditions kReferenceNetwork{50, 10, Micros{3'000}, Micros{2'000}, 0.001};
// A rede ruim do caso T08.
inline constexpr NetworkConditions kPoorNetwork{8, 8, Micros{3'000}, Micros{2'000}, 0.02};

// Vale daqui em diante, também para as conexões já abertas.
void setNetwork(const NetworkConditions& conditions);

// O que passou do computador para o aparelho desde a última chamada.
struct NetworkUse {
    std::uint64_t packets = 0;
    std::uint64_t bytes = 0;
    std::uint64_t lost = 0;
    Micros longestQueue{0}; // maior espera de um pacote na fila do roteador
};
[[nodiscard]] NetworkUse takeNetworkUse();

} // namespace md::test
