// Mensagens de pareamento e de controle. O que for aceito precisa sobreviver a uma ida e volta.
#include <cstdlib>

#include "md/core/messages.hpp"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    const md::BytesView input(data, size);
    if (const auto message = md::msg::decodeLink(input)) {
        const auto again = md::msg::decodeLink(md::msg::encode(*message));
        if (!again || again->index() != message->index()) std::abort();
    }
    if (const auto message = md::msg::decodeSession(input)) {
        const auto again = md::msg::decodeSession(md::msg::encode(*message));
        if (!again || again->index() != message->index()) std::abort();
    }
    return 0;
}
