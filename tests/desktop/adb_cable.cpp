// Cabo de ensaio: um aparelho de verdade, ligado só pelo adb, fala com o agente por um soquete que o
// adb encaminha. Substitui a busca nas portas USB; do canal em diante, tudo é o agente entregue.
#include <cstdlib>
#include <cstring>
#include <memory>
#include <utility>

#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include "md/transport/socket.hpp"
#include "md/usb/usb_host.hpp"

namespace md {

std::string_view toString(CableState state) {
    return state == CableState::Connected ? "connected" : "found";
}

// Aqui não há portas a acompanhar.
struct UsbHost::Slot {};

namespace {

CableDevice adbDevice() {
    return {"1", "Aparelho do adb", "adb", CableState::Connected};
}

std::unique_ptr<ByteChannel> openAdb() {
    const char* path = std::getenv("MD_ADB_CABLE");
    const int descriptor = path != nullptr ? ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0) : -1;
    if (descriptor < 0) return nullptr;
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    std::strncpy(address.sun_path, path, sizeof(address.sun_path) - 1);
    if (::connect(descriptor, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) != 0) {
        ::close(descriptor);
        return nullptr;
    }
    return std::make_unique<SocketChannel>(descriptor);
}

} // namespace

UsbHost::UsbHost(Events events, std::string salt)
    : events_(std::move(events)), salt_(std::move(salt)) {}
UsbHost::~UsbHost() = default;

bool UsbHost::available() const {
    return std::getenv("MD_ADB_CABLE") != nullptr;
}

void UsbHost::connectFirst() {
    auto channel = openAdb();
    if (!channel) return;
    events_.changed({adbDevice()});
    events_.connected(std::move(channel), adbDevice(), true);
}

void UsbHost::connect(const std::string& /*id*/) {
    connectFirst();
}

// NOLINTNEXTLINE(performance-unnecessary-value-param): a classe de verdade guarda a cópia.
void UsbHost::recall(std::vector<CableDevice> devices) {
    if (devices.empty()) return;
    if (auto channel = openAdb()) events_.connected(std::move(channel), adbDevice(), false);
}

void UsbHost::cancel(const std::string& /*id*/) {}
void UsbHost::cancelFirst() {}
// NOLINTNEXTLINE(performance-unnecessary-value-param): idem.
void UsbHost::setAutomatic(std::set<std::string> /*marks*/) {}

} // namespace md
