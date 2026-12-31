// O motor fala H.264 no formato Annex B, em que um código de início separa as unidades. A Apple usa o
// AVCC: o tamanho vem antes de cada uma, e os parâmetros vão à parte. Nada aqui depende do sistema, para
// os testes não precisarem de um codificador.
#pragma once

#include <cstddef>
#include <vector>

#include "md/core/bytes.hpp"

namespace md::ios {

// Parâmetros (SPS e depois PPS) de um quadro Annex B, sem código de início e sem repetição.
[[nodiscard]] std::vector<Bytes> parameterSets(BytesView annexB);

// Só o que interessa ao decodificador, cada unidade depois do próprio tamanho em 4 bytes. Os parâmetros
// ficam de fora: vão na descrição do formato.
[[nodiscard]] Bytes toAvcc(BytesView annexB);

// O caminho de volta, para o que o codificador do aparelho produz, com `parameters` na frente.
// `lengthSize` é quantos bytes guardam cada tamanho. Vazio quando algum deles passa do fim.
[[nodiscard]] Bytes toAnnexB(BytesView avcc, std::size_t lengthSize,
                             const std::vector<Bytes>& parameters);

} // namespace md::ios
