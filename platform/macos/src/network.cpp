// Placas de rede que alcançam outros aparelhos e o anúncio do serviço pelo Bonjour.
#include "md/system/network.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <utility>

#include <SystemConfiguration/SystemConfiguration.h>
#include <arpa/inet.h>
#include <dns_sd.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <sys/socket.h>

#include "md/macos/cf.hpp"
#include "md/transport/socket.hpp"

namespace md {
namespace {

struct Card {
    bool wireless = false;
    bool phone = false;
};

// As placas de verdade. As que máquinas virtuais, contêineres e VPNs criam não aparecem nesta lista.
std::map<std::string, Card> physicalCards() {
    std::map<std::string, Card> cards;
    const cf::Owned<CFArrayRef> all(SCNetworkInterfaceCopyAll());
    const CFIndex count = all ? CFArrayGetCount(all.get()) : 0;
    for (CFIndex i = 0; i < count; ++i) {
        const auto card = static_cast<SCNetworkInterfaceRef>(CFArrayGetValueAtIndex(all.get(), i));
        CFStringRef type = SCNetworkInterfaceGetInterfaceType(card);
        const auto is = [type](CFStringRef other) {
            return type != nullptr && CFEqual(type, other) != 0;
        };
        const bool wireless = is(kSCNetworkInterfaceTypeIEEE80211);
        if (!wireless && !is(kSCNetworkInterfaceTypeEthernet) && !is(kSCNetworkInterfaceTypeBond) &&
            !is(kSCNetworkInterfaceTypeVLAN)) {
            continue;
        }
        const std::string label = cf::string(SCNetworkInterfaceGetLocalizedDisplayName(card));
        const bool phone = label.starts_with("iPhone") || label.starts_with("iPad");
        cards[cf::string(SCNetworkInterfaceGetBSDName(card))] = {wireless, phone};
    }
    return cards;
}

} // namespace

std::vector<LanInterface> lanInterfaces() {
    std::vector<LanInterface> found;
    const std::map<std::string, Card> cards = physicalCards();
    ifaddrs* list = nullptr;
    if (getifaddrs(&list) != 0) return found;
    for (const ifaddrs* item = list; item != nullptr; item = item->ifa_next) {
        if (item->ifa_addr == nullptr || item->ifa_addr->sa_family != AF_INET) continue;
        if ((item->ifa_flags & IFF_UP) == 0 || (item->ifa_flags & IFF_RUNNING) == 0) continue;
        const auto card = cards.find(item->ifa_name);
        if (card == cards.end()) continue;
        sockaddr_in address{};
        std::memcpy(&address, item->ifa_addr, sizeof address);
        std::array<char, INET_ADDRSTRLEN> text{};
        inet_ntop(AF_INET, &address.sin_addr, text.data(), text.size());
        if (!isLocalAddress(text.data())) continue;
        found.push_back({item->ifa_name, text.data(), card->second.wireless, card->second.phone});
    }
    freeifaddrs(list);
    // Um segundo endereço na mesma placa não acrescenta escolha à pessoa. Fica o principal, que o
    // sistema lista antes.
    std::ranges::stable_sort(found, {}, &LanInterface::name);
    const auto repeated = std::ranges::unique(found, {}, &LanInterface::name);
    found.erase(repeated.begin(), repeated.end());
    return found;
}

// O macOS retira o anúncio quando esta ligação fecha, inclusive se o agente cair.
struct ServiceAnnouncement::Impl {
    explicit Impl(DNSServiceRef registered) : service(registered) {}
    ~Impl() { DNSServiceRefDeallocate(service); }
    Impl(const Impl&) = delete;
    Impl& operator=(const Impl&) = delete;

    const DNSServiceRef service;
};

ServiceAnnouncement::ServiceAnnouncement(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
ServiceAnnouncement::~ServiceAnnouncement() = default;

std::unique_ptr<ServiceAnnouncement>
ServiceAnnouncement::publish(const std::string& adapter, const std::string& name,
                             std::uint16_t port,
                             const std::map<std::string, std::string>& details) {
    const unsigned index = if_nametoindex(adapter.c_str());
    if (index == 0) return nullptr;
    TXTRecordRef text{};
    TXTRecordCreate(&text, 0, nullptr);
    for (const auto& [key, value] : details) {
        TXTRecordSetValue(&text, key.c_str(), static_cast<std::uint8_t>(value.size()),
                          value.data());
    }
    DNSServiceRef service = nullptr;
    const DNSServiceErrorType error = DNSServiceRegister(
        &service, 0, index, name.c_str(), kType, nullptr, nullptr, htons(port),
        TXTRecordGetLength(&text), TXTRecordGetBytesPtr(&text), nullptr, nullptr);
    TXTRecordDeallocate(&text);
    if (error != kDNSServiceErr_NoError) return nullptr;
    return std::unique_ptr<ServiceAnnouncement>(
        new ServiceAnnouncement(std::make_unique<Impl>(service)));
}

} // namespace md
