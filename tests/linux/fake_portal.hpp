// Portal da área de trabalho simulado, em um barramento só do teste. Registra o que foi pedido e
// responde como o teste mandar, no lugar da janela que o sistema mostraria à pessoa.
#pragma once

#include <array>
#include <atomic>
#include <cerrno>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <fstream>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include <sys/eventfd.h>

#include "dbus.hpp"
#include "md/linux/portal.hpp"
#include "observed.hpp"

namespace md::test {

// Barramento próprio e sem ativação de serviços: o portal de quem compila nunca é acionado.
class PrivateBus {
  public:
    explicit PrivateBus(const std::string& folder) {
        const std::string config = folder + "/barramento.conf";
        std::ofstream(config) << "<busconfig><listen>unix:dir=" << folder
                              << "</listen><policy context='default'><allow send_destination='*'/>"
                                 "<allow receive_sender='*'/><allow own='*'/></policy></busconfig>";
        const std::string command =
            "dbus-daemon --fork --print-address=1 --print-pid=1 --config-file=" + config;
        FILE* output = popen(command.c_str(), "r");
        std::array<char, 512> address{};
        if (output == nullptr || std::fgets(address.data(), address.size(), output) == nullptr ||
            std::fscanf(output, "%d", &pid_) != 1) {
            throw std::runtime_error("o dbus-daemon não iniciou");
        }
        pclose(output);
        std::string text(address.data());
        text.erase(text.find_last_not_of('\n') + 1);
        setenv("DBUS_SESSION_BUS_ADDRESS", text.c_str(), 1);
    }
    // Espera o processo sair, pois ele ainda apaga o próprio soquete.
    ~PrivateBus() {
        kill(pid_, SIGTERM);
        while (kill(pid_, 0) == 0) std::this_thread::sleep_for(Millis{1});
    }
    PrivateBus(const PrivateBus&) = delete;
    PrivateBus& operator=(const PrivateBus&) = delete;

  private:
    int pid_ = 0;
};

// Parte do ambiente que cria a tela para o portal e continua de pé quando ele cai.
class FakeBackend : public Observed {
  public:
    FakeBackend() : bus_(dbus::openUser()) {
        sd_bus_add_fallback(bus_.get(), nullptr, "/org/freedesktop/portal/desktop", onCall, this);
        sd_bus_request_name(bus_.get(), "org.freedesktop.impl.portal.desktop.ensaio", 0);
        thread_ = std::jthread([this](const std::stop_token& stop) {
            while (!stop.stop_requested()) {
                while (sd_bus_process(bus_.get(), nullptr) > 0) {
                }
                sd_bus_wait(bus_.get(), 5'000);
            }
        });
    }

    std::vector<std::string> closed;

  private:
    static int onCall(sd_bus_message* message, void* context, sd_bus_error* /*error*/) {
        auto& self = *static_cast<FakeBackend*>(context);
        self.change([&] { self.closed.emplace_back(sd_bus_message_get_path(message)); });
        return sd_bus_reply_method_return(message, "");
    }

    dbus::Bus bus_;
    std::jthread thread_;
};

class FakePortal : public Observed {
  public:
    // O que a "pessoa" e o ambiente respondem ao último passo de cada sessão.
    struct Answer {
        std::uint32_t code = 0; // 1 é a recusa
        std::uint32_t source = 4;
        std::uint32_t devices = 4;
        std::string token{};
    };
    struct Call {
        std::string member;
        std::string session;
        std::map<std::string, std::string> texts;
        std::map<std::string, std::uint32_t> numbers;
    };

    FakePortal() : bus_(dbus::openUser()) {
        sd_bus_add_fallback(bus_.get(), nullptr, kPath, onCall, this);
        sd_bus_request_name(bus_.get(), "org.freedesktop.portal.Desktop", 0);
        thread_ = std::jthread([this](const std::stop_token& stop) {
            while (!stop.stop_requested()) {
                if (frozen_) {
                    std::this_thread::sleep_for(Millis{1});
                    continue;
                }
                while (sd_bus_process(bus_.get(), nullptr) > 0) {
                }
                if (revoking_.exchange(false)) {
                    sd_bus_emit_signal(bus_.get(), session_.c_str(),
                                       "org.freedesktop.portal.Session", "Closed", "a{sv}", 0);
                }
                sd_bus_wait(bus_.get(), 5'000);
            }
        });
    }

    // Como a pessoa que clica em parar no indicador do sistema.
    void revoke() { revoking_ = true; }
    // Continua no barramento, mas não atende: os pedidos se acumulam até ele destravar.
    void freeze(bool frozen) { frozen_ = frozen; }
    // Primeiro pedido com esse nome, ou nulo. Só para uso sob a trava de Observed.
    [[nodiscard]] const Call* find(std::string_view member, std::size_t skip = 0) const {
        for (const Call& call : calls) {
            if (call.member == member && skip-- == 0) return &call;
        }
        return nullptr;
    }

    std::vector<Call> calls;
    std::string program;             // quem se apresentou, como o portal exige, antes de pedir
    bool registry = true;            // um portal antigo não conhece a apresentação
    std::vector<std::string> closed; // sessões encerradas pelo programa
    std::deque<Answer> answers;      // vazio deixa a janela aberta, sem resposta

  private:
    static constexpr const char* kPath = "/org/freedesktop/portal/desktop";

    static int onCall(sd_bus_message* message, void* context, sd_bus_error* /*error*/) {
        const int result = static_cast<FakePortal*>(context)->answer(message);
        return result < 0 ? result : 1;
    }

    int answer(sd_bus_message* message) {
        const std::string member = sd_bus_message_get_member(message);
        if (member == "Get") return property(message);
        if (member == "Register") return registration(message);
        if (member == "Close") {
            // Depois de reiniciar, o portal não conhece as sessões de antes.
            if (session_ != sd_bus_message_get_path(message)) return -ENOENT;
            change([&] { closed.emplace_back(sd_bus_message_get_path(message)); });
            return sd_bus_reply_method_return(message, "");
        }
        if (member == "ConnectToEIS") {
            const UniqueFd channel(eventfd(0, EFD_CLOEXEC));
            return sd_bus_reply_method_return(message, "h", channel.get());
        }
        return request(message, member);
    }

    static int property(sd_bus_message* message) {
        const char* interface = nullptr;
        const char* name = nullptr;
        sd_bus_message_read(message, "ss", &interface, &name);
        const bool remote = std::string_view(interface).ends_with("RemoteDesktop");
        const std::uint32_t value = std::string_view(name) != "version" ? 7U : remote ? 2U : 5U;
        return sd_bus_reply_method_return(message, "v", "u", value);
    }

    int registration(sd_bus_message* message) {
        if (!registry) return -EOPNOTSUPP;
        const char* id = nullptr;
        sd_bus_message_read(message, "s", &id);
        change([&] {
            if (calls.empty()) program = id;
        });
        return sd_bus_reply_method_return(message, "");
    }

    // Pedidos cujo resultado vem depois, por sinal.
    int request(sd_bus_message* message, const std::string& member) {
        Call call{member, {}, {}, {}};
        const char* text = nullptr;
        if (member != "CreateSession") {
            sd_bus_message_read(message, "o", &text);
            call.session = text;
        }
        if (member == "Start") sd_bus_message_read(message, "s", &text);
        dbus::forEachOption(message, [&](std::string_view key, const char* type) {
            if (*type == 's') call.texts[std::string(key)] = dbus::readText(message, type);
            if (*type == 'u') call.numbers[std::string(key)] = dbus::readNumber(message, type);
            if (*type == 'b')
                call.numbers[std::string(key)] = dbus::readFlag(message, type) ? 1 : 0;
        });
        std::string sender(sd_bus_message_get_sender(message) + 1);
        for (char& c : sender) c = c == '.' ? '_' : c;
        const std::string suffix = sender + "/" + call.texts["handle_token"];
        const std::string handle = std::string(kPath) + "/request/" + suffix;
        if (member == "CreateSession") session_ = std::string(kPath) + "/session/" + suffix;
        const int sent = sd_bus_reply_method_return(message, "o", handle.c_str());

        std::optional<Answer> answer = Answer{};
        change([&] {
            if (member == "Start") {
                answer.reset();
                if (!answers.empty()) {
                    answer = answers.front();
                    answers.pop_front();
                }
            }
            calls.push_back(std::move(call));
        });
        if (answer) respond(handle, member, *answer);
        return sent;
    }

    void respond(const std::string& handle, const std::string& member, const Answer& answer) {
        sd_bus_message* raw = nullptr;
        sd_bus_message_new_signal(bus_.get(), &raw, handle.c_str(),
                                  "org.freedesktop.portal.Request", "Response");
        const dbus::Message signal(raw);
        sd_bus_message_append(raw, "u", answer.code);
        {
            dbus::Options results(raw);
            if (member == "CreateSession") results.text("session_handle", session_);
            if (member == "Start" && answer.code == 0) {
                results.number("devices", answer.devices);
                if (!answer.token.empty()) results.text("restore_token", answer.token);
                sd_bus_message_append(raw, "{sv}", "streams", "a(ua{sv})", 1, 77U, 2, "source_type",
                                      "u", answer.source, "mapping_id", "s", "saida-virtual");
            }
        }
        sd_bus_send(bus_.get(), raw, nullptr);
    }

    dbus::Bus bus_;
    std::string session_;
    std::atomic<bool> revoking_{false};
    std::atomic<bool> frozen_{false};
    std::jthread thread_;
};

} // namespace md::test
