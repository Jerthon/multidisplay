// Lugar da tela em JSON, com os mesmos nomes no arquivo de preferências, no estado e nos pedidos.
#pragma once

#include <nlohmann/json.hpp>

#include "md/host/platform.hpp"

namespace md {

inline void put(nlohmann::json& object, const Placement& placement) {
    object["scale"] = placement.scale;
    if (!placement.spot) return;
    object["side"] = toString(placement.spot->side);
    // Sem alinhamento, só o lado foi escolhido, e o deslocamento não teria a que se referir.
    if (!placement.spot->align) return;
    object["align"] = toString(*placement.spot->align);
    object["shift"] = placement.spot->shift;
    object["neighbor"] = placement.spot->neighbor;
}

} // namespace md
