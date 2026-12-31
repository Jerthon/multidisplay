#include "avcc.hpp"

#include <algorithm>
#include <cstdint>
#include <utility>

#include "md/media/h264.hpp"

namespace md::ios {

std::vector<Bytes> parameterSets(BytesView annexB) {
    std::vector<Bytes> sets;
    for (const std::uint8_t wanted : {h264::kSps, h264::kPps}) {
        h264::forEachNal(annexB, [&](BytesView nal) {
            if (h264::nalType(nal[0]) != wanted) return;
            Bytes set(nal.begin(), nal.end());
            // Alguns codificadores repetem os parâmetros dentro do mesmo quadro.
            if (std::ranges::find(sets, set) == sets.end()) sets.push_back(std::move(set));
        });
    }
    return sets;
}

Bytes toAvcc(BytesView annexB) {
    Bytes frame;
    // Folga para os quadros divididos em muitas fatias: cada tamanho ocupa um byte a mais que o código curto.
    frame.reserve(annexB.size() + 64);
    ByteWriter writer(frame);
    h264::forEachNal(annexB, [&](BytesView nal) {
        switch (h264::nalType(nal[0])) {
        case h264::kSps:
        case h264::kPps:
        case h264::kDelimiter:
        case h264::kFiller: return;
        default: break;
        }
        writer.u32(static_cast<std::uint32_t>(nal.size()));
        writer.bytes(nal);
    });
    return frame;
}

Bytes toAnnexB(BytesView avcc, std::size_t lengthSize, const std::vector<Bytes>& parameters) {
    Bytes frame;
    for (const Bytes& set : parameters) h264::appendNal(frame, set);
    ByteReader reader(avcc);
    while (reader.remaining() > 0) {
        std::size_t size = 0;
        for (const std::uint8_t byte : reader.bytes(lengthSize)) size = size << 8 | byte;
        const BytesView nal = reader.bytes(size);
        if (!reader.ok() || nal.empty()) return {};
        h264::appendNal(frame, nal);
    }
    return frame;
}

} // namespace md::ios
