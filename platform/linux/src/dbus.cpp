// Chamadas ao D-Bus. O tipo de cada valor é conferido, porque quem responde é outro processo.
#include "dbus.hpp"

#include <cerrno>
#include <cstring>

#include "md/core/log.hpp"

namespace md::dbus {

Bus openUser() {
    sd_bus* bus = nullptr;
    return sd_bus_open_user(&bus) >= 0 ? Bus(bus) : Bus{};
}

Bus openSystem() {
    sd_bus* bus = nullptr;
    return sd_bus_open_system(&bus) >= 0 ? Bus(bus) : Bus{};
}

Message newCall(sd_bus* bus, const char* service, const char* path, const char* interface,
                const char* member) {
    sd_bus_message* message = nullptr;
    sd_bus_message_new_method_call(bus, &message, service, path, interface, member);
    return Message(message);
}

Message call(sd_bus* bus, sd_bus_message* request, std::uint64_t timeoutUs) {
    if (request == nullptr) return {};
    sd_bus_error error{};
    sd_bus_message* reply = nullptr;
    const int result = sd_bus_call(bus, request, timeoutUs, &error, &reply);
    if (result < 0) {
        log::debug("dbus", "{} falhou: {}", sd_bus_message_get_member(request),
                   error.name != nullptr ? error.name : std::strerror(-result));
    }
    sd_bus_error_free(&error);
    return Message(reply);
}

// A sd-bus só deixa sair de uma variante lida até o fim. O que não interessou a ninguém é pulado.
void forEachOption(sd_bus_message* message,
                   const std::function<void(std::string_view, const char*)>& visit) {
    if (sd_bus_message_enter_container(message, 'a', "{sv}") <= 0) return;
    while (sd_bus_message_enter_container(message, 'e', "sv") > 0) {
        const char* key = nullptr;
        sd_bus_message_read(message, "s", &key);
        char kind = 0;
        const char* type = nullptr;
        sd_bus_message_peek_type(message, &kind, &type);
        sd_bus_message_enter_container(message, 'v', type);
        visit(key, type);
        while (sd_bus_message_at_end(message, 0) == 0) {
            if (sd_bus_message_skip(message, nullptr) <= 0) break;
        }
        sd_bus_message_exit_container(message);
        sd_bus_message_exit_container(message);
    }
    sd_bus_message_exit_container(message);
}

std::string readText(sd_bus_message* message, const char* type) {
    const char* text = nullptr;
    const bool readable = std::strcmp(type, "s") == 0 || std::strcmp(type, "o") == 0;
    if (readable) sd_bus_message_read_basic(message, type[0], static_cast<void*>(&text));
    return text != nullptr ? text : "";
}

std::uint32_t readNumber(sd_bus_message* message, const char* type) {
    std::uint32_t value = 0;
    if (std::strcmp(type, "u") == 0) sd_bus_message_read_basic(message, 'u', &value);
    return value;
}

bool readFlag(sd_bus_message* message, const char* type) {
    int value = 0;
    if (std::strcmp(type, "b") == 0) sd_bus_message_read_basic(message, 'b', &value);
    return value != 0;
}

std::optional<std::uint32_t> numberProperty(sd_bus* bus, const char* service, const char* path,
                                            const char* interface, const char* name) {
    std::uint32_t value = 0;
    sd_bus_error error{};
    const int result =
        sd_bus_get_property_trivial(bus, service, path, interface, name, &error, 'u', &value);
    sd_bus_error_free(&error);
    return result == -ETIMEDOUT ? std::nullopt : std::optional(value);
}

} // namespace md::dbus
