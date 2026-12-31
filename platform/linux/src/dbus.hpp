// Envoltório mínimo do sd-bus: posse automática, chamadas com opções e leitura de variantes.
#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include <systemd/sd-bus.h>

namespace md::dbus {

// Liberação automática dos objetos da sd-bus.
struct BusDeleter {
    void operator()(sd_bus* bus) const { sd_bus_flush_close_unref(bus); }
};
struct MessageDeleter {
    void operator()(sd_bus_message* message) const { sd_bus_message_unref(message); }
};
struct SlotDeleter {
    void operator()(sd_bus_slot* slot) const { sd_bus_slot_unref(slot); }
};
using Bus = std::unique_ptr<sd_bus, BusDeleter>;
using Message = std::unique_ptr<sd_bus_message, MessageDeleter>;
using Slot = std::unique_ptr<sd_bus_slot, SlotDeleter>;

// Conexões próprias: o sd-bus não permite compartilhar uma entre threads.
[[nodiscard]] Bus openUser();
[[nodiscard]] Bus openSystem();

[[nodiscard]] Message newCall(sd_bus* bus, const char* service, const char* path,
                              const char* interface, const char* member);
// Envia e espera a resposta. Vazio em erro, já registrado sem o conteúdo da mensagem.
[[nodiscard]] Message call(sd_bus* bus, sd_bus_message* request,
                           std::uint64_t timeoutUs = 5'000'000);

// Escreve um dicionário a{sv}, fechado na destruição.
class Options {
  public:
    explicit Options(sd_bus_message* message) : message_(message) {
        sd_bus_message_open_container(message_, 'a', "{sv}");
    }
    ~Options() { sd_bus_message_close_container(message_); }
    Options(const Options&) = delete;
    Options& operator=(const Options&) = delete;

    Options& text(const char* key, const std::string& value) {
        sd_bus_message_append(message_, "{sv}", key, "s", value.c_str());
        return *this;
    }
    Options& number(const char* key, std::uint32_t value) {
        sd_bus_message_append(message_, "{sv}", key, "u", value);
        return *this;
    }
    Options& flag(const char* key, bool value) {
        sd_bus_message_append(message_, "{sv}", key, "b", value ? 1 : 0);
        return *this;
    }

  private:
    sd_bus_message* message_;
};

// Percorre um a{sv}. `visit` recebe a chave e a mensagem já dentro da variante, com o tipo dela;
// o que não for lido é pulado.
void forEachOption(sd_bus_message* message,
                   const std::function<void(std::string_view key, const char* type)>& visit);
[[nodiscard]] std::string readText(sd_bus_message* message, const char* type);
[[nodiscard]] std::uint32_t readNumber(sd_bus_message* message, const char* type);
[[nodiscard]] bool readFlag(sd_bus_message* message, const char* type);

// Lê uma propriedade numérica: zero se ela não existe, vazio se ninguém respondeu no prazo da conexão.
[[nodiscard]] std::optional<std::uint32_t> numberProperty(sd_bus* bus, const char* service,
                                                          const char* path, const char* interface,
                                                          const char* name);

} // namespace md::dbus
