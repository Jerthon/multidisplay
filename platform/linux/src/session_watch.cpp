// Bloqueio da tela, troca de usuário e suspensão, contados pelo logind e pela cortina do GNOME.
#include "md/system/session_watch.hpp"

#include <array>
#include <string>
#include <string_view>
#include <thread>
#include <utility>

#include <fcntl.h>
#include <poll.h>
#include <sys/eventfd.h>
#include <unistd.h>

#include "dbus.hpp"
#include "md/core/log.hpp"
#include "md/linux/portal.hpp"

namespace md {
namespace {

constexpr const char* kLogin = "org.freedesktop.login1";
constexpr const char* kManagerPath = "/org/freedesktop/login1";
constexpr const char* kManager = "org.freedesktop.login1.Manager";
constexpr const char* kSession = "org.freedesktop.login1.Session";

// Trata o que já chegou. Falso quando o barramento caiu.
bool drain(sd_bus* bus) {
    int handled = 0;
    while ((handled = sd_bus_process(bus, nullptr)) > 0) {
    }
    return handled == 0;
}

pollfd incoming(sd_bus* bus) {
    return {sd_bus_get_fd(bus), static_cast<short>(sd_bus_get_events(bus)), 0};
}

} // namespace

struct SessionWatch::Impl {
    explicit Impl(std::function<void(Presence)> callback)
        : changed(std::move(callback)), stop(::eventfd(0, EFD_CLOEXEC)), thread([this] { run(); }) {
    }
    ~Impl() {
        ::eventfd_write(stop.get(), 1);
        thread.join();
    }
    void run();

    const std::function<void(Presence)> changed;
    const UniqueFd stop;
    std::thread thread; // por último: usa os anteriores
};

namespace {

// O que a thread de observação sabe da sessão.
struct State {
    const std::function<void(Presence)>& changed;
    dbus::Bus bus;
    dbus::Bus desktop;
    std::string session;
    UniqueFd inhibitor; // adia a suspensão até as capturas pararem
    bool locked = false;
    bool curtain = false;
    bool active = true;
    bool sleeping = false;
    Presence reported = Presence::Here;

    void report() {
        const Presence now = !active || sleeping ? Presence::Away
                             : locked || curtain ? Presence::Locked
                                                 : Presence::Here;
        if (std::exchange(reported, now) != now) changed(now);
    }

    bool flag(const char* name, bool fallback) const {
        int value = fallback ? 1 : 0;
        sd_bus_error error{};
        const int result = sd_bus_get_property_trivial(bus.get(), kLogin, session.c_str(), kSession,
                                                       name, &error, 'b', &value);
        sd_bus_error_free(&error);
        return result >= 0 ? value != 0 : fallback;
    }

    void refresh() {
        locked = flag("LockedHint", false);
        active = flag("Active", true);
        report();
    }

    void inhibit() {
        const auto request = dbus::newCall(bus.get(), kLogin, kManagerPath, kManager, "Inhibit");
        if (!request) return;
        sd_bus_message_append(request.get(), "ssss", "sleep", "MultiDisplay",
                              "Encerrar a câmera, o microfone e a segunda tela", "delay");
        const auto reply = dbus::call(bus.get(), request.get());
        int descriptor = -1;
        if (reply && sd_bus_message_read(reply.get(), "h", &descriptor) > 0) {
            // A mensagem fecha o descritor dela ao terminar.
            inhibitor = UniqueFd(::fcntl(descriptor, F_DUPFD_CLOEXEC, 0));
        }
    }
};

} // namespace

SessionWatch::SessionWatch(std::function<void(Presence)> changed)
    : impl_(std::make_unique<Impl>(std::move(changed))) {}
SessionWatch::~SessionWatch() = default;

void SessionWatch::Impl::run() {
    State state{changed, dbus::openSystem(), dbus::openUser(), {}, {}};
    sd_bus* bus = state.bus.get();
    sd_bus* desktop = state.desktop.get();
    // "auto" encontra a sessão gráfica mesmo quando o agente roda como serviço do usuário.
    const auto request = bus != nullptr
                             ? dbus::newCall(bus, kLogin, kManagerPath, kManager, "GetSession")
                             : dbus::Message{};
    if (request) sd_bus_message_append(request.get(), "s", "auto");
    const auto reply = dbus::call(bus, request.get());
    const char* path = nullptr;
    if (!reply || sd_bus_message_read(reply.get(), "o", &path) <= 0) {
        log::warn("sistema", "o logind não informou a sessão; o bloqueio de tela não será notado");
        return;
    }
    state.session = path;

    sd_bus_match_signal(
        bus, nullptr, kLogin, path, "org.freedesktop.DBus.Properties", "PropertiesChanged",
        [](sd_bus_message*, void* context, sd_bus_error*) {
            static_cast<State*>(context)->refresh();
            return 0;
        },
        &state);
    // Alguns ambientes pedem o bloqueio por sinal antes de publicar o estado.
    sd_bus_match_signal(
        bus, nullptr, kLogin, path, kSession, "Lock",
        [](sd_bus_message*, void* context, sd_bus_error*) {
            auto& self = *static_cast<State*>(context);
            self.locked = true;
            self.report();
            return 0;
        },
        &state);
    sd_bus_match_signal(
        bus, nullptr, kLogin, kManagerPath, kManager, "PrepareForSleep",
        [](sd_bus_message* message, void* context, sd_bus_error*) {
            auto& self = *static_cast<State*>(context);
            int starting = 0;
            sd_bus_message_read(message, "b", &starting);
            self.sleeping = starting != 0;
            if (!self.sleeping) self.refresh();
            self.report();
            if (self.sleeping) {
                self.inhibitor.reset();
            } else {
                self.inhibit();
            }
            return 0;
        },
        &state);
    // O GNOME fecha as telas compartilhadas quando a cortina dele desce por falta de uso. O bloqueio só
    // vem depois do prazo que a pessoa escolheu, ou nunca.
    sd_bus_match_signal(
        desktop, nullptr, "org.gnome.Shell.ScreenShield", "/org/gnome/ScreenSaver",
        "org.gnome.ScreenSaver", "ActiveChanged",
        [](sd_bus_message* message, void* context, sd_bus_error*) {
            auto& self = *static_cast<State*>(context);
            int down = 0;
            sd_bus_message_read(message, "b", &down);
            self.curtain = down != 0;
            self.report();
            return 0;
        },
        &state);
    state.inhibit();
    state.refresh();

    while (drain(bus) && drain(desktop)) {
        std::array<pollfd, 3> set{{{stop.get(), POLLIN, 0}, incoming(bus), incoming(desktop)}};
        ::poll(set.data(), set.size(), -1);
        if ((set[0].revents & POLLIN) != 0) return;
    }
    log::warn("sistema", "o D-Bus parou de responder; o bloqueio não será mais notado");
}

} // namespace md
