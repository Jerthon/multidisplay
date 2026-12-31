// Leitura mínima de H.264 no formato Annex B: separar unidades NAL e reconhecer quadros de
// referência. A decodificação em si fica com o hardware ou com bibliotecas consolidadas.
#pragma once

#include <cstdint>
#include <functional>

#include "md/core/bytes.hpp"
#include "md/core/types.hpp"

namespace md::h264 {

enum NalType : std::uint8_t {
    kSlice = 1,
    kIdr = 5,
    kSei = 6,
    kSps = 7,
    kPps = 8,
    kDelimiter = 9,
    kFiller = 12,
    kStapA = 24,
    kFuA = 28,
};

[[nodiscard]] constexpr std::uint8_t nalType(std::uint8_t header) {
    return header & 0x1FU;
}

// Percorre as unidades NAL de um quadro, sem o código de início.
void forEachNal(BytesView accessUnit, const std::function<void(BytesView)>& visit);

// Verdadeiro quando o quadro pode ser decodificado sem os anteriores.
[[nodiscard]] bool isKeyframe(BytesView accessUnit);

// Verdadeiro quando o quadro traz também os parâmetros (SPS e PPS), ou seja, quando um
// decodificador recém-criado consegue começar por ele.
[[nodiscard]] bool startsSequence(BytesView accessUnit);

// Acrescenta uma unidade NAL a um quadro Annex B.
void appendNal(Bytes& accessUnit, BytesView nal);

// Escreve nos parâmetros do quadro (SPS) o que nem todo codificador declara: as cores são BT.709 e
// nenhum quadro sai fora de ordem. Sem isso, o decodificador escolhe as cores pelo tamanho da imagem
// e pode segurar cada quadro à espera de outros. Só entende os perfis Baseline e Main.
void completeParameters(Bytes& accessUnit);

// Maior taxa, em bits por segundo, do menor nível da norma que comporta a imagem.
[[nodiscard]] std::uint32_t levelBitrate(Size video, std::int32_t fps);

} // namespace md::h264
