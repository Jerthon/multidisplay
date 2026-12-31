// Posição das telas no GNOME, pelo serviço de configuração de telas do Mutter.
#include <algorithm>
#include <cmath>
#include <map>
#include <string_view>
#include <utility>

#include "dbus.hpp"
#include "layout.hpp"

namespace md::layout::gnome {
namespace {

constexpr const char* kService = "org.gnome.Mutter.DisplayConfig";
constexpr const char* kPath = "/org/gnome/Mutter/DisplayConfig";
// Vale enquanto as mesmas telas estiverem ligadas; nada é gravado nas preferências da pessoa.
constexpr std::uint32_t kTemporary = 1;
constexpr std::uint32_t kPhysicalLayout = 2;
// Produto que o Mutter dá às telas criadas pelo portal.
constexpr std::string_view kRemoteProduct = "Virtual remote monitor";

// Monitor ligado. Os ajustes de imagem são devolvidos como estavam: sem eles, o Mutter voltaria ao
// padrão e desligaria, por exemplo, o HDR de um monitor físico.
struct Monitor {
    std::string remote; // número de série de uma tela criada pelo portal; vazio nas outras
    std::string mode;
    Size pixels;
    std::vector<double> scales;
    std::optional<std::uint32_t> colorMode;
    std::optional<std::uint32_t> rgbRange;
    bool underscanning = false;
};

// Área da área de trabalho, mostrada por um monitor ou por vários em espelho.
struct Area {
    std::int32_t x = 0;
    std::int32_t y = 0;
    double scale = 1.0;
    std::uint32_t transform = 0;
    bool primary = false;
    std::vector<std::string> monitors;
};

// O que o Mutter informa e precisa receber de volta em um pedido de mudança.
struct State {
    std::uint32_t serial = 0;
    std::map<std::string, Monitor> monitors;
    std::vector<Area> areas;
    std::optional<std::uint32_t> layoutMode;
    bool layoutModeWritable = false;
};

std::vector<double> readNumbers(sd_bus_message* message) {
    std::vector<double> numbers;
    sd_bus_message_enter_container(message, 'a', "d");
    for (double value = 0.0; sd_bus_message_read_basic(message, 'd', &value) > 0;) {
        numbers.push_back(value);
    }
    sd_bus_message_exit_container(message);
    return numbers;
}

// Só interessa o modo em uso; os demais são percorridos para avançar na mensagem.
void readModes(sd_bus_message* message, Monitor& monitor) {
    sd_bus_message_enter_container(message, 'a', "(siiddada{sv})");
    while (sd_bus_message_enter_container(message, 'r', "siiddada{sv}") > 0) {
        const char* id = "";
        Size pixels;
        double refresh = 0.0;
        double preferredScale = 0.0;
        sd_bus_message_read(message, "siidd", &id, &pixels.width, &pixels.height, &refresh,
                            &preferredScale);
        std::vector<double> scales = readNumbers(message);
        bool current = false;
        dbus::forEachOption(message, [&](std::string_view key, const char* type) {
            if (key == "is-current") current = dbus::readFlag(message, type);
        });
        if (current) {
            monitor.mode = id;
            monitor.pixels = pixels;
            monitor.scales = std::move(scales);
        }
        sd_bus_message_exit_container(message);
    }
    sd_bus_message_exit_container(message);
}

void readMonitors(sd_bus_message* message, State& state) {
    sd_bus_message_enter_container(message, 'a', "((ssss)a(siiddada{sv})a{sv})");
    while (sd_bus_message_enter_container(message, 'r', "(ssss)a(siiddada{sv})a{sv}") > 0) {
        const char* connector = "";
        const char* vendor = "";
        const char* product = "";
        const char* serial = "";
        sd_bus_message_read(message, "(ssss)", &connector, &vendor, &product, &serial);
        Monitor& monitor = state.monitors[connector];
        if (product == kRemoteProduct) monitor.remote = serial;
        readModes(message, monitor);
        dbus::forEachOption(message, [&](std::string_view key, const char* type) {
            if (key == "color-mode") monitor.colorMode = dbus::readNumber(message, type);
            if (key == "rgb-range") monitor.rgbRange = dbus::readNumber(message, type);
            if (key == "is-underscanning") monitor.underscanning = dbus::readFlag(message, type);
        });
        sd_bus_message_exit_container(message);
    }
    sd_bus_message_exit_container(message);
}

// Áreas da mesa. Monitores espelhados dividem uma só, e por isso cada uma tem uma lista.
void readAreas(sd_bus_message* message, State& state) {
    sd_bus_message_enter_container(message, 'a', "(iiduba(ssss)a{sv})");
    while (sd_bus_message_enter_container(message, 'r', "iiduba(ssss)a{sv}") > 0) {
        Area area;
        int primary = 0;
        sd_bus_message_read(message, "iidub", &area.x, &area.y, &area.scale, &area.transform,
                            &primary);
        area.primary = primary != 0;
        sd_bus_message_enter_container(message, 'a', "(ssss)");
        const char* connector = "";
        while (sd_bus_message_read(message, "(ssss)", &connector, nullptr, nullptr, nullptr) > 0) {
            area.monitors.emplace_back(connector);
        }
        sd_bus_message_exit_container(message);
        sd_bus_message_skip(message, "a{sv}");
        sd_bus_message_exit_container(message);
        state.areas.push_back(std::move(area));
    }
    sd_bus_message_exit_container(message);
}

// `serial` volta no pedido de mudança: o ambiente recusa se algo mudou nesse meio-tempo.
std::optional<State> readState(sd_bus* bus) {
    const dbus::Message request = dbus::newCall(bus, kService, kPath, kService, "GetCurrentState");
    const dbus::Message reply = dbus::call(bus, request.get());
    if (!reply) return std::nullopt;
    State state;
    sd_bus_message_read(reply.get(), "u", &state.serial);
    readMonitors(reply.get(), state);
    readAreas(reply.get(), state);
    dbus::forEachOption(reply.get(), [&](std::string_view key, const char* type) {
        if (key == "layout-mode") state.layoutMode = dbus::readNumber(reply.get(), type);
        if (key == "supports-changing-layout-mode") {
            state.layoutModeWritable = dbus::readFlag(reply.get(), type);
        }
    });
    return state;
}

Output describe(const State& state, const Area& area, const Desktop& desktop) {
    const Monitor& monitor = state.monitors.at(area.monitors.front());
    Output output;
    output.name = area.monitors.front();
    output.serial = monitor.remote;
    // Transformações ímpares são giros de 90 ou 270 graus.
    output.pixels = area.transform % 2 == 1 ? monitor.pixels.transposed() : monitor.pixels;
    output.scale = area.scale;
    output.scales = monitor.scales;
    output.area = {static_cast<double>(area.x), static_cast<double>(area.y),
                   desktop.extent(output.pixels.width, area.scale),
                   desktop.extent(output.pixels.height, area.scale)};
    return output;
}

} // namespace

Desktop read() {
    Desktop desktop;
    const dbus::Bus bus = dbus::openUser();
    const auto state = bus ? readState(bus.get()) : std::nullopt;
    if (!state) return desktop;
    // Sem escala fracionária, o GNOME arruma as telas em pixels, e não em pontos.
    const bool physical = state->layoutMode == kPhysicalLayout;
    desktop.extent = [physical](double pixels, double scale) {
        return physical ? pixels : std::round(pixels / scale);
    };
    for (const Area& area : state->areas) {
        if (area.monitors.empty() || !state->monitors.contains(area.monitors.front())) continue;
        desktop.outputs.push_back(describe(*state, area, desktop));
    }
    return desktop;
}

bool apply(const Desktop& desktop) {
    const dbus::Bus bus = dbus::openUser();
    const auto state = bus ? readState(bus.get()) : std::nullopt;
    if (!state) return false;
    std::map<std::string_view, const Output*> wanted;
    for (const Output& output : desktop.outputs) wanted.emplace(output.name, &output);

    const dbus::Message request =
        dbus::newCall(bus.get(), kService, kPath, kService, "ApplyMonitorsConfig");
    sd_bus_message* message = request.get();
    sd_bus_message_append(message, "uu", state->serial, kTemporary);
    sd_bus_message_open_container(message, 'a', "(iiduba(ssa{sv}))");
    for (const Area& area : state->areas) {
        const auto found =
            area.monitors.empty() ? wanted.end() : wanted.find(area.monitors.front());
        // Alguma tela foi ligada ou desligada depois da leitura: a conta não vale mais.
        if (found == wanted.end()) return false;
        const Output& output = *found->second;
        sd_bus_message_open_container(message, 'r', "iiduba(ssa{sv})");
        sd_bus_message_append(message, "iidub", static_cast<int>(std::lround(output.area.x)),
                              static_cast<int>(std::lround(output.area.y)), output.scale,
                              area.transform, area.primary ? 1 : 0);
        sd_bus_message_open_container(message, 'a', "(ssa{sv})");
        for (const std::string& connector : area.monitors) {
            const Monitor& monitor = state->monitors.at(connector);
            sd_bus_message_open_container(message, 'r', "ssa{sv}");
            sd_bus_message_append(message, "ss", connector.c_str(), monitor.mode.c_str());
            {
                dbus::Options options(message);
                if (monitor.underscanning) options.flag("underscanning", true);
                if (monitor.colorMode) options.number("color-mode", *monitor.colorMode);
                if (monitor.rgbRange) options.number("rgb-range", *monitor.rgbRange);
            }
            sd_bus_message_close_container(message);
        }
        sd_bus_message_close_container(message);
        sd_bus_message_close_container(message);
    }
    sd_bus_message_close_container(message);
    {
        dbus::Options options(message);
        if (state->layoutModeWritable && state->layoutMode) {
            options.number("layout-mode", *state->layoutMode);
        }
    }
    return dbus::call(bus.get(), message) != nullptr;
}

} // namespace md::layout::gnome
