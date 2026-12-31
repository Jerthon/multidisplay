#include "md/macos/virtual_display.hpp"

#include <algorithm>
#include <array>
#include <string>
#include <thread>
#include <utility>

#include <fcntl.h>
#include <objc/runtime.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include "display_protocol.hpp"
#include "md/core/clock.hpp"
#include "md/core/log.hpp"
#include "md/macos/displays.hpp"
#include "process.hpp"

namespace md {
namespace {

// Mais do que o processo da tela espera, somando todas as etapas dele.
constexpr timeval kAnswerLimit{25, 0};
// Quanto a tela pode demorar a sumir. Uma nova do mesmo aparelho é recusada enquanto a antiga existe.
constexpr Micros kVanishLimit{3'000'000};
constexpr Millis kStep{25};

struct Call {
    const char* type;
    const char* name;
};
// Tudo o que o processo da tela vai pedir a classes que a Apple pode mudar sem avisar.
constexpr std::array<Call, 18> kCalls{{
    {"CGVirtualDisplay", "initWithDescriptor:"},
    {"CGVirtualDisplay", "applySettings:"},
    {"CGVirtualDisplay", "displayID"},
    {"CGVirtualDisplayDescriptor", "setQueue:"},
    {"CGVirtualDisplayDescriptor", "setName:"},
    {"CGVirtualDisplayDescriptor", "setMaxPixelsWide:"},
    {"CGVirtualDisplayDescriptor", "setMaxPixelsHigh:"},
    {"CGVirtualDisplayDescriptor", "setSizeInMillimeters:"},
    {"CGVirtualDisplayDescriptor", "setVendorID:"},
    {"CGVirtualDisplayDescriptor", "setProductID:"},
    {"CGVirtualDisplayDescriptor", "setSerialNum:"},
    {"CGVirtualDisplayDescriptor", "setRedPrimary:"},
    {"CGVirtualDisplayDescriptor", "setGreenPrimary:"},
    {"CGVirtualDisplayDescriptor", "setBluePrimary:"},
    {"CGVirtualDisplayDescriptor", "setWhitePoint:"},
    {"CGVirtualDisplaySettings", "setModes:"},
    {"CGVirtualDisplaySettings", "setHiDPI:"},
    {"CGVirtualDisplayMode", "initWithWidth:height:refreshRate:"},
}};

} // namespace

bool VirtualDisplay::supported() {
    return std::ranges::all_of(kCalls, [](const Call& call) {
        const Class type = objc_lookUpClass(call.type);
        return type != nullptr &&
               class_getInstanceMethod(type, sel_registerName(call.name)) != nullptr;
    });
}

std::unique_ptr<VirtualDisplay> VirtualDisplay::create(std::int32_t number, Size pixels,
                                                       double scale) {
    std::array<int, 2> ends{-1, -1};
    if (::socketpair(AF_UNIX, SOCK_STREAM, 0, ends.data()) != 0) return nullptr;
    for (const int end : ends) ::fcntl(end, F_SETFD, FD_CLOEXEC);
    const int on = 1;
    ::setsockopt(ends[0], SOL_SOCKET, SO_NOSIGPIPE, &on, sizeof on);
    ::setsockopt(ends[0], SOL_SOCKET, SO_RCVTIMEO, &kAnswerLimit, sizeof kAnswerLimit);
    const pid_t holder =
        startProgram({programBeside(holder::kProgram), std::to_string(number)}, ends[1]);
    ::close(ends[1]);
    if (holder < 0) {
        ::close(ends[0]);
        log::error("tela", "falta o programa que cria a tela virtual");
        return nullptr;
    }
    std::unique_ptr<VirtualDisplay> display(new VirtualDisplay(holder, ends[0]));
    if (display->reshape(pixels, scale)) return display;
    log::error("tela", "o macOS não criou a tela virtual");
    return nullptr;
}

VirtualDisplay::~VirtualDisplay() {
    ::close(channel_);
    endProgram(holder_, kVanishLimit);
    if (id_ == kCGNullDirectDisplay) return;
    const Micros limit = SteadyClock::instance().now() + kVanishLimit;
    const auto present = [this] {
        const auto list = displays::online();
        return std::ranges::find(list, id_) != list.end();
    };
    while (present() && SteadyClock::instance().now() < limit) std::this_thread::sleep_for(kStep);
}

bool VirtualDisplay::reshape(Size pixels, double scale) {
    holder::Reply reply;
    if (!holder::send(channel_, holder::Request{pixels.width, pixels.height, scale}) ||
        !holder::receive(channel_, reply) || reply.display == kCGNullDirectDisplay) {
        return false;
    }
    id_ = reply.display;
    const std::size_t count = std::min<std::size_t>(reply.count, reply.scales.size());
    std::vector<double> scales(reply.scales.begin(), reply.scales.begin() + count);
    const std::lock_guard lock(mutex_);
    shape_ = {pixels, reply.scale, std::move(scales)};
    return true;
}

bool VirtualDisplay::alive() const {
    char next = 0;
    return ::recv(channel_, &next, sizeof next, MSG_PEEK | MSG_DONTWAIT) != 0;
}

VirtualDisplay::Shape VirtualDisplay::shape() const {
    const std::lock_guard lock(mutex_);
    return shape_;
}

} // namespace md
