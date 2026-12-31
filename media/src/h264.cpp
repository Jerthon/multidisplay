#include "md/media/h264.hpp"

#include <algorithm>
#include <array>
#include <cstring>

namespace md::h264 {
namespace {

// Tabela A-1 da norma, em blocos de 16x16. Os níveis abaixo do 3 não comportam nem 640x360, e os
// que só repetem o limite do vizinho ficam de fora.
struct Level {
    std::int32_t blocksPerSecond;
    std::int32_t blocks;
    std::uint32_t megabits;
};
constexpr std::array<Level, 7> kLevels{{{40'500, 1'620, 10},
                                        {108'000, 3'600, 14},
                                        {216'000, 5'120, 20},
                                        {245'760, 8'192, 20},
                                        {522'240, 8'704, 50},
                                        {589'824, 22'080, 135},
                                        {983'040, 36'864, 240}}};
// O perfil Baseline conta também os cabeçalhos das unidades NAL, com 20% a mais.
constexpr std::uint32_t kNalBits = 1'200'000;

// Posição do próximo 00 00 01 a partir de `from`, ou o fim dos dados.
std::size_t findStartCode(BytesView data, std::size_t from) {
    while (from + 3 <= data.size()) {
        // memchr é vetorizado pela libc; quadros grandes são varridos em microssegundos.
        const void* found = std::memchr(data.data() + from + 2, 1, data.size() - from - 2);
        if (found == nullptr) return data.size();
        const auto one =
            static_cast<std::size_t>(static_cast<const std::uint8_t*>(found) - data.data());
        if (data[one - 1] == 0 && data[one - 2] == 0) return one - 2;
        from = one - 1;
    }
    return data.size();
}

} // namespace

void forEachNal(BytesView accessUnit, const std::function<void(BytesView)>& visit) {
    std::size_t start = findStartCode(accessUnit, 0);
    while (start < accessUnit.size()) {
        const std::size_t begin = start + 3;
        const std::size_t next = findStartCode(accessUnit, begin);
        std::size_t end = next;
        // Zeros antes do código seguinte são preenchimento, inclusive o do código de 4 bytes.
        while (end > begin && accessUnit[end - 1] == 0) --end;
        if (end > begin) visit(accessUnit.subspan(begin, end - begin));
        start = next;
    }
}

bool isKeyframe(BytesView accessUnit) {
    bool found = false;
    forEachNal(accessUnit, [&found](BytesView nal) { found |= nalType(nal[0]) == kIdr; });
    return found;
}

bool startsSequence(BytesView accessUnit) {
    bool sps = false;
    bool pps = false;
    bool idr = false;
    forEachNal(accessUnit, [&](BytesView nal) {
        const std::uint8_t type = nalType(nal[0]);
        sps |= type == kSps;
        pps |= type == kPps;
        idr |= type == kIdr;
    });
    return sps && pps && idr;
}

void appendNal(Bytes& accessUnit, BytesView nal) {
    constexpr std::array<std::uint8_t, 4> kStartCode{0, 0, 0, 1};
    accessUnit.insert(accessUnit.end(), kStartCode.begin(), kStartCode.end());
    accessUnit.insert(accessUnit.end(), nal.begin(), nal.end());
}

std::uint32_t levelBitrate(Size video, std::int32_t fps) {
    const std::int32_t blocks = ((video.width + 15) / 16) * ((video.height + 15) / 16);
    const auto* level = std::ranges::find_if(kLevels, [&](const Level& candidate) {
        return blocks <= candidate.blocks && blocks * fps <= candidate.blocksPerSecond;
    });
    return (level != kLevels.end() ? *level : kLevels.back()).megabits * kNalBits;
}

} // namespace md::h264
