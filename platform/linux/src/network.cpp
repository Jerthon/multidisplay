// Placas de rede que alcançam outros aparelhos e o anúncio do serviço pelo Avahi.
#include "md/linux/network.hpp"

#include <algorithm>
#include <array>
#include <filesystem>
#include <format>
#include <utility>

#include <arpa/inet.h>
#include <ifaddrs.h>
#include <net/if.h>

#include "dbus.hpp"
#include "md/transport/socket.hpp"

namespace md {
namespace {

constexpr const char* kAvahi = "org.freedesktop.Avahi";
constexpr const char* kServer = "org.freedesktop.Avahi.Server";
constexpr const char* kGroup = "org.freedesktop.Avahi.EntryGroup";
constexpr std::int32_t kIpv4 = 0;

// Só placas ligadas a um barramento têm o atalho "device". Uma ponte ou agregação herda isso das
// placas que a formam; as redes internas de máquinas virtuais e containers, não.
bool reachesOutside(const std::filesystem::path& interface) {
    std::error_code error;
    if (std::filesystem::exists(interface / "device", error)) return true;
#ifdef MD_TEST_HOOKS
    if (interface.filename() == "lo" || std::filesystem::exists(interface / "bridge", error)) {
        return true;
    }
#endif
    return std::ranges::any_of(std::filesystem::directory_iterator(interface, error),
                               [](const auto& entry) {
                                   return entry.path().filename().string().starts_with("lower_") &&
                                          reachesOutside(entry.path());
                               });
}

} // namespace

std::vector<LanInterface> lanInterfaces() {
    std::vector<LanInterface> found;
    ifaddrs* list = nullptr;
    if (getifaddrs(&list) != 0) return found;
    for (const ifaddrs* item = list; item != nullptr; item = item->ifa_next) {
        if (item->ifa_addr == nullptr || item->ifa_addr->sa_family != AF_INET) continue;
        if ((item->ifa_flags & IFF_UP) == 0 || (item->ifa_flags & IFF_RUNNING) == 0) continue;
        const std::filesystem::path device =
            std::filesystem::path("/sys/class/net") / item->ifa_name;
        if (!reachesOutside(device)) continue;
        std::array<char, INET_ADDRSTRLEN> text{};
        const auto* address = reinterpret_cast<const sockaddr_in*>(item->ifa_addr);
        inet_ntop(AF_INET, &address->sin_addr, text.data(), text.size());
        if (!isLocalAddress(text.data())) continue;
        std::error_code error;
        found.push_back(
            {item->ifa_name, text.data(), std::filesystem::exists(device / "wireless", error)});
    }
    freeifaddrs(list);
    // Um segundo endereço na mesma placa não acrescenta escolha à pessoa. Fica o principal, que o
    // sistema lista antes.
    std::ranges::stable_sort(found, {}, &LanInterface::name);
    const auto repeated = std::ranges::unique(found, {}, &LanInterface::name);
    found.erase(repeated.begin(), repeated.end());
    return found;
}

bool avahiAvailable() {
    const dbus::Bus bus = dbus::openSystem();
    if (!bus) return false;
    const auto request = dbus::newCall(bus.get(), kAvahi, "/", kServer, "GetVersionString");
    return dbus::call(bus.get(), request.get(), 1'000'000) != nullptr;
}

// O Avahi retira o anúncio quando esta conexão fecha, inclusive se o agente cair.
struct ServiceAnnouncement::Impl {
    dbus::Bus bus;
};

ServiceAnnouncement::ServiceAnnouncement(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
ServiceAnnouncement::~ServiceAnnouncement() = default;

std::unique_ptr<ServiceAnnouncement>
ServiceAnnouncement::publish(const std::string& adapter, const std::string& name,
                             std::uint16_t port,
                             const std::map<std::string, std::string>& details) {
    dbus::Bus bus = dbus::openSystem();
    const unsigned index = if_nametoindex(adapter.c_str());
    if (!bus || index == 0) return nullptr;
    const auto create = dbus::newCall(bus.get(), kAvahi, "/", kServer, "EntryGroupNew");
    const auto created = dbus::call(bus.get(), create.get());
    const char* path = nullptr;
    if (!created || sd_bus_message_read(created.get(), "o", &path) <= 0) return nullptr;

    const auto add = dbus::newCall(bus.get(), kAvahi, path, kGroup, "AddService");
    if (!add) return nullptr;
    sd_bus_message_append(add.get(), "iiussssq", static_cast<std::int32_t>(index), kIpv4, 0U,
                          name.c_str(), kType, "", "", port);
    sd_bus_message_open_container(add.get(), 'a', "ay");
    for (const auto& [key, value] : details) {
        const std::string entry = std::format("{}={}", key, value);
        sd_bus_message_append_array(add.get(), 'y', entry.data(), entry.size());
    }
    sd_bus_message_close_container(add.get());
    if (!dbus::call(bus.get(), add.get())) return nullptr;
    const auto commit = dbus::newCall(bus.get(), kAvahi, path, kGroup, "Commit");
    if (!dbus::call(bus.get(), commit.get())) return nullptr;
    return std::unique_ptr<ServiceAnnouncement>(
        new ServiceAnnouncement(std::make_unique<Impl>(std::move(bus))));
}

} // namespace md
