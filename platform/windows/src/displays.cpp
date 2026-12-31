// Leitura e mudança das telas. As funções do GDI cuidam do tamanho e do lugar; o que elas não contam, como
// a quem uma tela pertence e a escala, vem da configuração de vídeo do Windows (CCD).
#include "displays.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cwctype>
#include <utility>

#include <cfgmgr32.h>

#include "md/core/log.hpp"
#include "md/windows/win32.hpp"

namespace md::win {
namespace {

// As escalas que os ajustes do Windows oferecem.
constexpr std::array<double, 12> kScales{1.0, 1.25, 1.5, 1.75, 2.0, 2.25,
                                         2.5, 3.0,  3.5, 4.0,  4.5, 5.0};

// Pedidos de escala que os próprios ajustes do Windows usam e que não têm nome nos cabeçalhos. Os
// valores são passos a partir da escala recomendada para o monitor.
constexpr auto kReadScale = static_cast<DISPLAYCONFIG_DEVICE_INFO_TYPE>(~2U);
constexpr auto kWriteScale = static_cast<DISPLAYCONFIG_DEVICE_INFO_TYPE>(~3U);
struct ScaleRange {
    DISPLAYCONFIG_DEVICE_INFO_HEADER header{};
    std::int32_t lowest = 0;
    std::int32_t current = 0;
    std::int32_t highest = 0;
};
struct ScaleChoice {
    DISPLAYCONFIG_DEVICE_INFO_HEADER header{};
    std::int32_t step = 0;
};

// Ligações entre as saídas das placas e a área de trabalho.
struct Topology {
    std::vector<DISPLAYCONFIG_PATH_INFO> paths;
    std::vector<DISPLAYCONFIG_MODE_INFO> modes;
};

Topology query(UINT32 which) {
    Topology found;
    UINT32 paths = 0;
    UINT32 modes = 0;
    LONG result = ERROR_INSUFFICIENT_BUFFER;
    // Um monitor pode chegar entre uma pergunta e outra, e então falta espaço.
    while (result == ERROR_INSUFFICIENT_BUFFER) {
        if (::GetDisplayConfigBufferSizes(which, &paths, &modes) != ERROR_SUCCESS) return {};
        found.paths.resize(paths);
        found.modes.resize(modes);
        result = ::QueryDisplayConfig(which, &paths, found.paths.data(), &modes, found.modes.data(),
                                      nullptr);
    }
    if (result != ERROR_SUCCESS) return {};
    found.paths.resize(paths);
    found.modes.resize(modes);
    return found;
}

template <class Info>
bool ask(DISPLAYCONFIG_DEVICE_INFO_TYPE type, LUID adapter, UINT32 id, Info& info) {
    info.header = {type, sizeof info, adapter, id};
    return ::DisplayConfigGetDeviceInfo(&info.header) == ERROR_SUCCESS;
}

// Número do aparelho em "…SWD#MultiDisplay#2#…", como o serviço da tela o registra. Zero nos demais.
std::int32_t ownerIn(std::wstring_view path, std::wstring_view separator) {
    std::wstring lower(path);
    std::ranges::transform(lower, lower.begin(), [](wchar_t c) { return std::towlower(c); });
    std::wstring mark = L"swd";
    mark.append(separator).append(L"multidisplay").append(separator);
    const std::size_t at = lower.find(mark);
    return at == std::wstring::npos ? 0 : ::_wtoi(lower.c_str() + at + mark.size());
}

// O dispositivo do qual um monitor depende é a placa de vídeo dele, que aqui é a tela criada.
std::int32_t ownerOfMonitor(std::wstring interfacePath) {
    // "\\?\DISPLAY#MODELO#LIGAÇÃO#{classe}" descreve o dispositivo "DISPLAY\MODELO\LIGAÇÃO".
    if (interfacePath.size() < 4) return 0;
    std::wstring device = interfacePath.substr(4, interfacePath.rfind(L'#') - 4);
    std::ranges::replace(device, L'#', L'\\');
    DEVINST monitor = 0;
    DEVINST parent = 0;
    std::array<wchar_t, MAX_DEVICE_ID_LEN> name{};
    if (::CM_Locate_DevNodeW(&monitor, device.data(), CM_LOCATE_DEVNODE_NORMAL) != CR_SUCCESS ||
        ::CM_Get_Parent(&parent, monitor, 0) != CR_SUCCESS ||
        ::CM_Get_Device_IDW(parent, name.data(), name.size(), 0) != CR_SUCCESS) {
        return 0;
    }
    return ownerIn(name.data(), L"\\");
}

std::int32_t ownerOf(const DISPLAYCONFIG_PATH_INFO& path) {
    DISPLAYCONFIG_ADAPTER_NAME adapter{};
    if (ask(DISPLAYCONFIG_DEVICE_INFO_GET_ADAPTER_NAME, path.targetInfo.adapterId,
            path.targetInfo.id, adapter)) {
        if (const std::int32_t owner = ownerIn(adapter.adapterDevicePath, L"#")) return owner;
    }
    DISPLAYCONFIG_TARGET_DEVICE_NAME target{};
    if (!ask(DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_NAME, path.targetInfo.adapterId,
             path.targetInfo.id, target)) {
        return 0;
    }
    return ownerOfMonitor(target.monitorDevicePath);
}

void readScale(const DISPLAYCONFIG_PATH_INFO& path, Display& display) {
    ScaleRange range;
    if (!ask(kReadScale, path.sourceInfo.adapterId, path.sourceInfo.id, range)) return;
    const std::int32_t recommended = -range.lowest;
    const std::int32_t last =
        std::min<std::int32_t>(recommended + range.highest, kScales.size() - 1);
    const std::int32_t current = recommended + range.current;
    if (recommended < 0 || current < 0 || current > last) return;
    display.scale = kScales[static_cast<std::size_t>(current)];
    display.scales.assign(kScales.begin(), kScales.begin() + last + 1);
}

bool writeScale(const DISPLAYCONFIG_PATH_INFO& path, double scale) {
    ScaleRange range;
    if (!ask(kReadScale, path.sourceInfo.adapterId, path.sourceInfo.id, range)) return false;
    const auto wanted =
        std::ranges::min_element(kScales, {}, [&](double each) { return std::abs(each - scale); });
    ScaleChoice choice;
    choice.header = {kWriteScale, sizeof choice, path.sourceInfo.adapterId, path.sourceInfo.id};
    choice.step = static_cast<std::int32_t>(wanted - kScales.begin()) + range.lowest;
    return ::DisplayConfigSetDeviceInfo(&choice.header) == ERROR_SUCCESS;
}

std::wstring deviceOf(const DISPLAYCONFIG_PATH_INFO& path) {
    DISPLAYCONFIG_SOURCE_DEVICE_NAME source{};
    return ask(DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME, path.sourceInfo.adapterId,
               path.sourceInfo.id, source)
               ? source.viewGdiDeviceName
               : L"";
}

bool sameSource(const DISPLAYCONFIG_PATH_INFO& a, const DISPLAYCONFIG_PATH_INFO& b) {
    return a.sourceInfo.id == b.sourceInfo.id &&
           a.sourceInfo.adapterId.LowPart == b.sourceInfo.adapterId.LowPart &&
           a.sourceInfo.adapterId.HighPart == b.sourceInfo.adapterId.HighPart;
}

// Uma ligação por imagem: dois monitores que repetem a mesma contam como um.
std::vector<DISPLAYCONFIG_PATH_INFO> activePaths() {
    std::vector<DISPLAYCONFIG_PATH_INFO> result;
    for (const DISPLAYCONFIG_PATH_INFO& path : query(QDC_ONLY_ACTIVE_PATHS).paths) {
        const bool repeated = std::ranges::any_of(
            result, [&](const DISPLAYCONFIG_PATH_INFO& known) { return sameSource(known, path); });
        if (!repeated) result.push_back(path);
    }
    return result;
}

// O lugar e o tamanho segundo a configuração de vídeo, para quando o GDI não os diz.
const DISPLAYCONFIG_SOURCE_MODE* sourceModeOf(const DISPLAYCONFIG_PATH_INFO& path,
                                              const std::vector<DISPLAYCONFIG_MODE_INFO>& modes) {
    const UINT32 at = path.sourceInfo.modeInfoIdx;
    const bool known =
        at < modes.size() && modes[at].infoType == DISPLAYCONFIG_MODE_INFO_TYPE_SOURCE;
    return known ? &modes[at].sourceMode : nullptr;
}

DEVMODEW emptyMode() {
    DEVMODEW mode{};
    mode.dmSize = sizeof mode;
    return mode;
}

std::optional<Display> describe(const DISPLAYCONFIG_PATH_INFO& path,
                                const std::vector<DISPLAYCONFIG_MODE_INFO>& modes) {
    Display display;
    display.device = deviceOf(path);
    if (display.device.empty()) return std::nullopt;
    DEVMODEW mode = emptyMode();
    if (::EnumDisplaySettingsExW(display.device.c_str(), ENUM_CURRENT_SETTINGS, &mode, 0) != 0) {
        display.corner = {mode.dmPosition.x, mode.dmPosition.y};
        display.pixels = {static_cast<std::int32_t>(mode.dmPelsWidth),
                          static_cast<std::int32_t>(mode.dmPelsHeight)};
    } else if (const DISPLAYCONFIG_SOURCE_MODE* source = sourceModeOf(path, modes)) {
        display.corner = {source->position.x, source->position.y};
        display.pixels = {static_cast<std::int32_t>(source->width),
                          static_cast<std::int32_t>(source->height)};
    } else {
        return std::nullopt;
    }
    display.name = narrow(monitorName(display.device));
    display.owner = ownerOf(path);
    readScale(path, display);
    return display;
}

// ---- Mesa ----

// As telas que têm lugar próprio: mover a que repete outra moveria também a outra.
std::vector<Display> placedDisplays() {
    std::vector<Display> found = displays();
    std::erase_if(found, [](const Display& display) { return !display.twin.empty(); });
    return found;
}

layout::Desktop readLayout() {
    layout::Desktop desktop;
    // As coordenadas do Windows já são em pixels, seja qual for a escala.
    desktop.extent = [](double pixels, double /*scale*/) { return pixels; };
    const std::vector<Display> found = placedDisplays();
    LONG left = 0;
    LONG top = 0;
    for (const Display& display : found) {
        left = std::min(left, display.corner.x);
        top = std::min(top, display.corner.y);
    }
    for (const Display& display : found) {
        layout::Output output;
        output.name = display.name;
        if (display.owner != 0) output.serial = display.name;
        output.pixels = display.pixels;
        output.scale = display.scale;
        output.scales = display.scales;
        output.area = {static_cast<double>(display.corner.x - left),
                       static_cast<double>(display.corner.y - top),
                       static_cast<double>(display.pixels.width),
                       static_cast<double>(display.pixels.height)};
        desktop.outputs.push_back(std::move(output));
    }
    return desktop;
}

const layout::Output* outputOf(const layout::Desktop& desktop, const Display& display) {
    const auto found = std::ranges::find(desktop.outputs, display.name, &layout::Output::name);
    return found == desktop.outputs.end() ? nullptr : &*found;
}

bool atOrigin(const Display& display) {
    return display.corner.x == 0 && display.corner.y == 0;
}

// Só anota. Aplicadas uma a uma, as posições do meio do caminho se sobreporiam.
bool noteCorner(const Display& display, POINT corner) {
    DEVMODEW mode = emptyMode();
    mode.dmFields = DM_POSITION;
    mode.dmPosition = {corner.x, corner.y};
    return ::ChangeDisplaySettingsExW(display.device.c_str(), &mode, nullptr,
                                      CDS_UPDATEREGISTRY | CDS_NORESET,
                                      nullptr) == DISP_CHANGE_SUCCESSFUL;
}
bool applyLayout(const layout::Desktop& wanted) {
    const std::vector<Display> now = placedDisplays();
    const auto primary = std::ranges::find_if(now, atOrigin);
    const layout::Output* origin = primary == now.end() ? nullptr : outputOf(wanted, *primary);
    if (origin == nullptr) return false;
    bool moved = false;
    for (const Display& display : now) {
        const layout::Output* output = outputOf(wanted, display);
        if (output == nullptr) return false;
        const POINT corner{std::lround(output->area.x - origin->area.x),
                           std::lround(output->area.y - origin->area.y)};
        if (corner.x == display.corner.x && corner.y == display.corner.y) continue;
        if (!noteCorner(display, corner)) return false;
        moved = true;
    }
    if (moved && ::ChangeDisplaySettingsExW(nullptr, nullptr, nullptr, 0, nullptr) !=
                     DISP_CHANGE_SUCCESSFUL) {
        return false;
    }
    bool scaled = true;
    for (const DISPLAYCONFIG_PATH_INFO& path : activePaths()) {
        const std::string name = narrow(monitorName(deviceOf(path)));
        const auto output = std::ranges::find(wanted.outputs, name, &layout::Output::name);
        if (output == wanted.outputs.end() || !output->scaled) continue;
        scaled = writeScale(path, output->scale) && scaled;
    }
    return scaled;
}

} // namespace

std::vector<Display> displays() {
    std::vector<Display> result;
    const Topology now = query(QDC_ONLY_ACTIVE_PATHS);
    for (const DISPLAYCONFIG_PATH_INFO& path : now.paths) {
        auto display = describe(path, now.modes);
        if (!display) continue;
        // Dois monitores da pessoa que repetem a mesma imagem contam como um.
        const bool repeated =
            display->owner == 0 && std::ranges::any_of(result, [&](const Display& known) {
                return known.owner == 0 && known.device == display->device;
            });
        if (!repeated) result.push_back(std::move(*display));
    }
    findTwins(result);
    return result;
}

void findTwins(std::vector<Display>& found) {
    for (Display& ours : found) {
        ours.twin.clear();
        if (ours.owner == 0) continue;
        const Display* twin = nullptr;
        for (const Display& other : found) {
            const bool together =
                other.corner.x == ours.corner.x && other.corner.y == ours.corner.y;
            if (&other == &ours || !together) continue;
            // Entre vários, o da pessoa, que é o que os programas conhecem.
            if (twin == nullptr || other.owner == 0) twin = &other;
        }
        if (twin != nullptr) ours.twin = twin->device;
    }
}

std::optional<Display> displayOf(std::int32_t owner) {
    for (Display& display : displays()) {
        if (display.owner == owner) return std::move(display);
    }
    return std::nullopt;
}

MonitorSet connectedMonitors() {
    MonitorSet found; // o mesmo monitor aparece uma vez para cada imagem que poderia mostrar
    for (const DISPLAYCONFIG_PATH_INFO& path : query(QDC_ALL_PATHS).paths) {
        const auto& target = path.targetInfo;
        if (target.targetAvailable == 0) continue;
        found.emplace(target.adapterId.HighPart, target.adapterId.LowPart, target.id);
    }
    return found;
}

std::optional<Display> mainMonitor() {
    for (Display& display : displays()) {
        if (atOrigin(display) && display.owner == 0) return std::move(display);
    }
    return std::nullopt;
}

void keepMain(const std::string& name) {
    const auto kept = [&] {
        const std::vector<Display> now = displays();
        const auto main = std::ranges::find(now, name, &Display::name);
        return main == now.end() || atOrigin(*main);
    };
    if (kept()) return;
    Topology now = query(QDC_ONLY_ACTIVE_PATHS);
    const auto own = std::ranges::find_if(now.paths, [&](const DISPLAYCONFIG_PATH_INFO& path) {
        return narrow(monitorName(deviceOf(path))) == name;
    });
    if (own == now.paths.end() || own->sourceInfo.modeInfoIdx >= now.modes.size()) return;
    // O principal é o que começa em zero. Deslocar todas juntas mantém a disposição entre elas.
    const POINTL origin = now.modes[own->sourceInfo.modeInfoIdx].sourceMode.position;
    for (DISPLAYCONFIG_MODE_INFO& mode : now.modes) {
        if (mode.infoType != DISPLAYCONFIG_MODE_INFO_TYPE_SOURCE) continue;
        mode.sourceMode.position.x -= origin.x;
        mode.sourceMode.position.y -= origin.y;
    }
    const LONG result = ::SetDisplayConfig(static_cast<UINT32>(now.paths.size()), now.paths.data(),
                                           static_cast<UINT32>(now.modes.size()), now.modes.data(),
                                           SDC_APPLY | SDC_USE_SUPPLIED_DISPLAY_CONFIG |
                                               SDC_ALLOW_CHANGES | SDC_SAVE_TO_DATABASE);
    if (result != ERROR_SUCCESS || !kept()) {
        log::warn("tela", "o monitor deixou de ser o principal ({})", result);
    }
}

void extendTo(std::int32_t owner) {
    Topology all = query(QDC_ALL_PATHS);
    const auto active = [](const DISPLAYCONFIG_PATH_INFO& path) {
        return (path.flags & DISPLAYCONFIG_PATH_ACTIVE) != 0;
    };
    // Só esta tela entra. As outras ficam como estão, inclusive as que a pessoa desligou.
    std::vector<DISPLAYCONFIG_PATH_INFO> wanted;
    for (const DISPLAYCONFIG_PATH_INFO& path : all.paths) {
        if (active(path) && ownerOf(path) != owner) wanted.push_back(path);
    }
    const auto free = std::ranges::find_if(all.paths, [&](const DISPLAYCONFIG_PATH_INFO& path) {
        return path.targetInfo.targetAvailable != 0 && ownerOf(path) == owner &&
               std::ranges::none_of(wanted,
                                    [&](const auto& other) { return sameSource(other, path); });
    });
    if (free == all.paths.end()) return;
    DISPLAYCONFIG_PATH_INFO& own = wanted.emplace_back(*free);
    own.flags |= DISPLAYCONFIG_PATH_ACTIVE;
    // Sem dizer o modo, vale o preferido do monitor.
    own.sourceInfo.modeInfoIdx = DISPLAYCONFIG_PATH_MODE_IDX_INVALID;
    own.targetInfo.modeInfoIdx = DISPLAYCONFIG_PATH_MODE_IDX_INVALID;
    const LONG result = ::SetDisplayConfig(static_cast<UINT32>(wanted.size()), wanted.data(),
                                           static_cast<UINT32>(all.modes.size()), all.modes.data(),
                                           SDC_APPLY | SDC_USE_SUPPLIED_DISPLAY_CONFIG |
                                               SDC_ALLOW_CHANGES | SDC_SAVE_TO_DATABASE);
    if (result == ERROR_SUCCESS) return;
    log::warn("tela", "o Windows recusou a tela nova ({}) e vai estender todas", result);
    extendAll();
}

void extendAll() {
    const LONG result = ::SetDisplayConfig(0, nullptr, 0, nullptr, SDC_APPLY | SDC_TOPOLOGY_EXTEND);
    if (result != ERROR_SUCCESS) log::warn("tela", "o Windows não estendeu as telas ({})", result);
}

bool resize(const Display& display, Size pixels) {
    DEVMODEW mode = emptyMode();
    // Um giro escolhido nos ajustes deitaria a imagem, que já vem na posição do aparelho.
    mode.dmFields = DM_PELSWIDTH | DM_PELSHEIGHT | DM_DISPLAYORIENTATION;
    mode.dmPelsWidth = static_cast<DWORD>(pixels.width);
    mode.dmPelsHeight = static_cast<DWORD>(pixels.height);
    mode.dmDisplayOrientation = DMDO_DEFAULT;
    return ::ChangeDisplaySettingsExW(display.device.c_str(), &mode, nullptr, CDS_UPDATEREGISTRY,
                                      nullptr) == DISP_CHANGE_SUCCESSFUL;
}

layout::Environment desktopLayout() {
    // O Windows guarda uma disposição para cada conjunto de monitores e a retoma quando uma tela chega
    // ou sai.
    return {readLayout, applyLayout, true};
}

} // namespace md::win
