// Preferências em JSON, que a pessoa pode ler para saber o que fica gravado.
#include "md/host/settings.hpp"

#include <algorithm>
#include <array>
#include <set>
#include <utility>

#include <nlohmann/json.hpp>

#include "md/core/messages.hpp"
#include "placement_json.hpp"

namespace md {
namespace {

constexpr std::array<std::string_view, 3> kOrientations{"automatic", "landscape", "portrait"};

// Lê um campo se ele existir com o tipo esperado.
template <class T>
void read(const nlohmann::json& object, const char* key, T& value) {
    const auto found = object.find(key);
    if (found == object.end()) return;
    if constexpr (std::is_same_v<T, bool>) {
        if (found->is_boolean()) value = found->get<bool>();
    } else if constexpr (std::is_arithmetic_v<T>) {
        if (found->is_number()) value = found->get<T>();
    } else {
        if (found->is_string()) value = found->get<T>();
    }
}

} // namespace

std::string_view toString(Orientation value) {
    return kOrientations[static_cast<std::size_t>(value)];
}
std::optional<Orientation> orientationFromString(std::string_view text) {
    const auto found = std::ranges::find(kOrientations, text);
    if (found == kOrientations.end()) return std::nullopt;
    return static_cast<Orientation>(found - kOrientations.begin());
}

std::string toJson(const HostSettings& settings) {
    nlohmann::json devices = nlohmann::json::object();
    for (const auto& [id, preferences] : settings.devices) {
        nlohmann::json entry{{"profile", toString(preferences.profile)},
                             {"orientation", toString(preferences.orientation)}};
        if (preferences.placement) put(entry, *preferences.placement);
        if (preferences.mirrored) entry["mirrored"] = true;
        if (preferences.number != 0) entry["number"] = preferences.number;
        if (!preferences.cable.empty()) entry["cable"] = preferences.cable;
        devices[id] = std::move(entry);
    }
    return nlohmann::json{
        {"displayName", settings.displayName},   {"touchWithScreen", settings.touchWithScreen},
        {"startScreen", settings.startScreen},   {"rememberScreen", settings.rememberScreen},
        {"maxShortSide", settings.maxShortSide}, {"networkInterface", settings.networkInterface},
        {"usbAutomatic", settings.usbAutomatic}, {"devices", std::move(devices)},
    }
        .dump(2);
}

// O arquivo pode ter sido editado à mão ou vir de outra versão, então cada valor é conferido.
HostSettings settingsFromJson(std::string_view json) {
    HostSettings settings;
    const nlohmann::json root = nlohmann::json::parse(json, nullptr, false);
    if (!root.is_object()) return settings;
    read(root, "displayName", settings.displayName);
    settings.displayName = msg::sanitizeLabel(settings.displayName);
    read(root, "touchWithScreen", settings.touchWithScreen);
    read(root, "startScreen", settings.startScreen);
    read(root, "rememberScreen", settings.rememberScreen);
    std::int32_t side = settings.maxShortSide;
    read(root, "maxShortSide", side);
    if (side == 800 || side == 1200 || side == 1600) settings.maxShortSide = side;
    read(root, "networkInterface", settings.networkInterface);
    read(root, "usbAutomatic", settings.usbAutomatic);

    const auto devices = root.find("devices");
    if (devices == root.end() || !devices->is_object()) return settings;
    std::set<std::int32_t> numbers;
    for (const auto& [id, entry] : devices->items()) {
        if (!entry.is_object() || std::cmp_greater_equal(settings.devices.size(), kMaxDevices)) {
            continue;
        }
        const auto text = [&](const char* key) {
            std::string value;
            read(entry, key, value);
            return value;
        };
        DevicePreferences preferences;
        preferences.profile =
            qualityProfileFromString(text("profile")).value_or(preferences.profile);
        preferences.orientation =
            orientationFromString(text("orientation")).value_or(preferences.orientation);
        if (const auto chosen = sideFromString(text("side"))) {
            Placement placement{1.0, Spot{*chosen, alignFromString(text("align")), 0.0, {}}};
            read(entry, "scale", placement.scale);
            placement.scale = std::clamp(placement.scale, 1.0, 3.0);
            read(entry, "shift", placement.spot->shift);
            read(entry, "neighbor", placement.spot->neighbor);
            preferences.placement = std::move(placement);
        }
        read(entry, "mirrored", preferences.mirrored);
        // Dois aparelhos com o mesmo número teriam dispositivos com o mesmo nome.
        std::int32_t number = 0;
        read(entry, "number", number);
        if (number > 0 && number <= kMaxDevices && numbers.insert(number).second) {
            preferences.number = number;
        }
        read(entry, "cable", preferences.cable);
        settings.devices[id] = preferences;
    }
    return settings;
}

} // namespace md
