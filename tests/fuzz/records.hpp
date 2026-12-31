// Sequência de dados separados no tempo: avanço em microssegundos, tamanho e conteúdo. Um formato
// próprio permite escrever amostras válidas, de onde o libFuzzer chega mais longe.
#pragma once

#include "md/core/bytes.hpp"
#include "md/core/clock.hpp"

namespace md::fuzz {

template <class F>
void forEachRecord(BytesView input, F&& visit) {
    ByteReader reader(input);
    Micros now{1'000'000};
    while (reader.remaining() > 4) {
        now += Micros{reader.u16()};
        const BytesView data =
            reader.bytes(std::min<std::size_t>(reader.u16(), reader.remaining()));
        visit(data, now);
    }
}

inline void appendRecord(Bytes& out, std::uint16_t advance, BytesView data) {
    ByteWriter writer(out);
    writer.u16(advance);
    writer.u16(static_cast<std::uint16_t>(data.size()));
    writer.bytes(data);
}

} // namespace md::fuzz
