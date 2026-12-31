// Quadros do cabo USB, em pedaços de tamanhos quaisquer.
#include <algorithm>
#include <cstdlib>

#include "md/core/mux.hpp"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    if (size < 1) return 0;
    const std::size_t step = data[0] + 1U;
    const md::BytesView input(data + 1, size - 1);
    md::FrameDecoder decoder;
    for (std::size_t at = 0; at < input.size(); at += step) {
        const auto piece = input.subspan(at, std::min(step, input.size() - at));
        const bool valid = decoder.feed(piece, [](md::Message&& message) {
            // O teto por fluxo é a garantia de memória; nenhuma mensagem pode passar dele.
            if (message.payload.size() > md::mux::maxMessageSize(message.stream)) std::abort();
        });
        if (!valid) break;
    }
    return 0;
}
