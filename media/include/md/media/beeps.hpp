// Os dois bipes que a pessoa ouve ao testar o som de um aparelho.
#pragma once

#include <cstddef>

namespace md {

// Amostra na posição pedida, em mono a 48 kHz. Depois do segundo bipe, só silêncio.
[[nodiscard]] float beepAt(std::size_t position);

} // namespace md
