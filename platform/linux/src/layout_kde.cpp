// Posição das telas no KDE, lida e aplicada pelo kscreen-doctor.
#include <algorithm>
#include <cmath>
#include <format>
#include <utility>

#include <nlohmann/json.hpp>

#include "layout.hpp"
#include "process.hpp"

namespace md::layout::kde {
namespace {

constexpr Micros kTimeout{1'000'000};

// O programa separa o pedido pelos pontos e não acha uma saída com pontos no nome, como a nossa, que
// leva o identificador do aplicativo. Ele também não acusa o erro. Nesse caso vale o número.
std::string addressOf(const Output& output) {
    const bool dotted = output.name.find('.') != std::string::npos;
    return "output." + (dotted ? std::to_string(output.number) : output.name);
}

std::string positionOf(const Output& output) {
    return std::format("{}.position.{},{}", addressOf(output), std::lround(output.area.x),
                       std::lround(output.area.y));
}

} // namespace

// O formato não é documentado. Qualquer surpresa vale como não saber, e nada é movido.
Desktop read() {
    Desktop desktop;
    desktop.extent = [](double pixels, double scale) { return std::ceil(pixels / scale); };
    const auto text = runProgram({"kscreen-doctor", "-j"}, kTimeout);
    if (!text) return desktop;
    const nlohmann::json root = nlohmann::json::parse(*text, nullptr, false);
    if (!root.is_object() || !root.contains("outputs")) return desktop;
    try {
        for (const nlohmann::json& item : root["outputs"]) {
            Output found;
            found.name = item.at("name").get<std::string>();
            found.number = item.at("id").get<int>();
            // Só as telas físicas dizem se estão ligadas. Uma virtual, enquanto existe, está.
            if (!item.value("enabled", true)) continue;
            found.scale = std::max(item.value("scale", 1.0), 0.1);
            found.pixels = {item.at("size").at("width").get<std::int32_t>(),
                            item.at("size").at("height").get<std::int32_t>()};
            const int rotation = item.value("rotation", 1);
            // Girado de lado, o monitor ocupa a mesa com largura e altura trocadas.
            if (rotation == 2 || rotation == 8) std::swap(found.pixels.width, found.pixels.height);
            found.area = {item.at("pos").at("x").get<double>(),
                          item.at("pos").at("y").get<double>(),
                          desktop.extent(found.pixels.width, found.scale),
                          desktop.extent(found.pixels.height, found.scale)};
            desktop.outputs.push_back(std::move(found));
        }
    } catch (const nlohmann::json::exception&) {
        return {};
    }
    return desktop;
}

bool apply(const Desktop& desktop) {
    std::vector<std::string> command{"kscreen-doctor"};
    for (const Output& output : desktop.outputs) {
        if (output.scaled) {
            command.push_back(std::format("{}.scale.{:.2f}", addressOf(output), output.scale));
        }
        if (output.moved) command.push_back(positionOf(output));
    }
    return runProgram(command, kTimeout * 3).has_value();
}

} // namespace md::layout::kde
