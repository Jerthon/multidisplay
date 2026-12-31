#include "md/macos/displays.hpp"

#include <cstddef>
#include <cstdint>
#include <format>

#include <ColorSync/ColorSync.h>

#include "display_protocol.hpp"
#include "md/macos/cf.hpp"
#include "process.hpp"

namespace md::displays {
namespace {

// Nenhum Mac chega perto disto.
constexpr std::uint32_t kMost = 32;
// Várias vezes o que uma mudança levou no Mac mais lento em que foi medida.
constexpr Micros kChangeLimit{5'000'000};

template <class List>
std::vector<CGDirectDisplayID> listed(List list) {
    std::vector<CGDirectDisplayID> ids(kMost);
    std::uint32_t count = 0;
    if (list(kMost, ids.data(), &count) != kCGErrorSuccess) count = 0;
    ids.resize(count);
    return ids;
}

} // namespace

std::vector<CGDirectDisplayID> active() {
    std::vector<CGDirectDisplayID> ids = listed(CGGetActiveDisplayList);
    std::erase_if(ids, [](CGDirectDisplayID id) {
        return CGDisplayMirrorsDisplay(id) != kCGNullDirectDisplay;
    });
    return ids;
}

std::vector<CGDirectDisplayID> online() {
    return listed(CGGetOnlineDisplayList);
}

std::string nameOf(CGDirectDisplayID id) {
    // A de um aparelho pode precisar ser refeita, e nada garante a ela o mesmo UUID.
    const std::uint32_t number = CGDisplaySerialNumber(id);
    if (CGDisplayVendorNumber(id) == kVendor && CGDisplayModelNumber(id) == kModel && number != 0) {
        return std::format("multidisplay-{}", number);
    }
    const cf::Owned<CFUUIDRef> uuid(CGDisplayCreateUUIDFromDisplayID(id));
    const cf::Owned<CFStringRef> name(uuid ? CFUUIDCreateString(nullptr, uuid.get()) : nullptr);
    return name ? cf::string(name.get()) : std::format("display-{}", id);
}

RectF areaOf(CGDirectDisplayID id) {
    const CGRect bounds = CGDisplayBounds(id);
    return {bounds.origin.x, bounds.origin.y, bounds.size.width, bounds.size.height};
}

double scaleOf(CGDirectDisplayID id) {
    const cf::Owned<CGDisplayModeRef> mode(CGDisplayCopyDisplayMode(id));
    const std::size_t points = mode ? CGDisplayModeGetWidth(mode.get()) : 0;
    if (points == 0) return 1.0;
    return static_cast<double>(CGDisplayModeGetPixelWidth(mode.get())) /
           static_cast<double>(points);
}

bool change(const std::vector<Change>& changes) {
    std::vector<std::string> arguments{programBeside(holder::kProgram), holder::kChange};
    for (const Change& each : changes) {
        for (const std::int64_t value :
             {static_cast<std::int64_t>(each.kind), std::int64_t{each.display},
              std::int64_t{each.first}, std::int64_t{each.second}, std::int64_t{each.points}}) {
            arguments.push_back(std::to_string(value));
        }
    }
    const pid_t program = startProgram(arguments);
    return program > 0 && endProgram(program, kChangeLimit);
}

} // namespace md::displays
