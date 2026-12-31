// Endereços aceitos pelo MultiDisplay, iguais em todos os sistemas.
#include <charconv>
#include <cstdint>

#include "address.hpp"

namespace md {

std::string Endpoint::toString() const {
    const bool v6 = address.find(':') != std::string::npos;
    return (v6 ? "[" + address + "]" : address) + ":" + std::to_string(port);
}

// Só endereço numérico: resolver um nome contaria ao DNS a quem este aparelho se conecta.
std::optional<Endpoint> Endpoint::parse(std::string_view text) {
    const std::size_t colon = text.rfind(':');
    if (colon == std::string_view::npos || colon == 0) return std::nullopt;
    std::string_view host = text.substr(0, colon);
    const std::string_view digits = text.substr(colon + 1);
    if (host.front() == '[' && host.back() == ']') host = host.substr(1, host.size() - 2);

    Endpoint endpoint{std::string(host), 0};
    const auto [end, error] =
        std::from_chars(digits.data(), digits.data() + digits.size(), endpoint.port);
    sockaddr_storage native{};
    if (error != std::errc{} || end != digits.data() + digits.size() || endpoint.port == 0 ||
        toNative(endpoint, native) == 0) {
        return std::nullopt;
    }
    return endpoint;
}

// Redes privadas, enlace local e o próprio computador. O MultiDisplay não se conecta a mais nada.
bool isLocalAddress(const std::string& address) {
    sockaddr_storage native{};
    if (toNative({address, 0}, native) == 0) return false;
    if (native.ss_family == AF_INET) {
        const std::uint32_t ip =
            ntohl(reinterpret_cast<const sockaddr_in&>(native).sin_addr.s_addr);
        return ip >> 24U == 10 || ip >> 20U == 0xAC1 || ip >> 16U == 0xC0A8 ||
               ip >> 16U == 0xA9FE || ip >> 24U == 127;
    }
    const in6_addr& v6 = reinterpret_cast<const sockaddr_in6&>(native).sin6_addr;
    return (v6.s6_addr[0] & 0xFEU) == 0xFC || IN6_IS_ADDR_LINKLOCAL(&v6) ||
           IN6_IS_ADDR_LOOPBACK(&v6);
}

} // namespace md
