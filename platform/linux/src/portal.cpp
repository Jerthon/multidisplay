// Uma thread por sessão do portal. Toda espera tem prazo e pode ser abandonada: ele às vezes trava.
#include "md/linux/portal.hpp"

#include <array>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <format>
#include <string_view>
#include <utility>

#include <fcntl.h>
#include <poll.h>
#include <sys/eventfd.h>
#include <unistd.h>

#include "dbus.hpp"
#include "desktop.hpp"
#include "md/core/log.hpp"
#include "md/transport/identity.hpp"

namespace md {
namespace {

constexpr const char* kService = "org.freedesktop.portal.Desktop";
constexpr const char* kPath = "/org/freedesktop/portal/desktop";
constexpr const char* kScreenCast = "org.freedesktop.portal.ScreenCast";
constexpr const char* kRemoteDesktop = "org.freedesktop.portal.RemoteDesktop";
constexpr const char* kRegistry = "org.freedesktop.host.portal.Registry";
// O nome do atalho no menu, sem a extensão.
constexpr const char* kAppId = "br.multidisplay.Host";
constexpr std::uint32_t kVirtualSource = 4;
constexpr std::uint32_t kPointerDevice = 2;
constexpr std::uint32_t kTouchDevice = 4;
constexpr std::uint32_t kCursorEmbedded = 2;
constexpr std::uint32_t kPersistUntilRevoked = 2;
// Um portal travado costuma se recuperar em pouco mais de um minuto, e a tela abre sozinha.
constexpr Micros kLongWait{120'000'000};
// Para o que não depende da pessoa.
constexpr Micros kShortWait{5'000'000};
constexpr std::uint64_t kCloseWaitUs = 2'000'000;

} // namespace

void UniqueFd::reset() {
    if (fd_ >= 0) ::close(std::exchange(fd_, -1));
}

std::optional<PortalSupport> queryPortal(Micros patience) {
    const dbus::Bus bus = dbus::openUser();
    if (!bus) return PortalSupport{};
    sd_bus_set_method_call_timeout(bus.get(), static_cast<std::uint64_t>(patience.count()));
    constexpr std::array<std::array<const char*, 2>, 4> kProperties{
        {{kScreenCast, "version"},
         {kScreenCast, "AvailableSourceTypes"},
         {kRemoteDesktop, "version"},
         {kRemoteDesktop, "AvailableDeviceTypes"}}};
    std::array<std::uint32_t, kProperties.size()> values{};
    for (std::size_t i = 0; i < kProperties.size(); ++i) {
        const auto [interface, name] = kProperties[i];
        const auto value = dbus::numberProperty(bus.get(), kService, kPath, interface, name);
        if (!value) return std::nullopt;
        values[i] = *value;
    }
    PortalSupport support;
    support.screenCastVersion = values[0];
    support.virtualScreen = (values[1] & kVirtualSource) != 0;
    support.remoteDesktopVersion = values[2];
    // ConnectToEIS só existe a partir da versão 2.
    support.touch = support.remoteDesktopVersion >= 2 && (values[3] & kTouchDevice) != 0;
    return support;
}

// Executa a sequência de pedidos do portal e depois vigia a sessão até alguém encerrá-la.
class PortalSession::Worker {
  public:
    Worker(PortalSession& owner, ScreenRequest request)
        : owner_(owner), events_(owner.events_), request_(std::move(request)),
          bus_(dbus::openUser()) {}

    void run() {
        if (!bus_) return fail(Reason::Unsupported);
        watchPortal();
        introduce();
        ScreenGrant grant;
        Reason reason = negotiate(grant);
        if (reason == Reason::Unsupported && !request_.token.empty()) {
            // O que foi lembrado não serve mais para uma tela virtual; a pessoa escolhe de novo.
            closeSession();
            request_.token.clear();
            reason = negotiate(grant);
        }
        if (reason != Reason::None) {
            closeSession();
            return fail(reason);
        }
        events_.granted(std::move(grant));
        while (!stopped() && !revoked_) step();
        if (revoked_ && !stopped()) {
            events_.revoked();
        } else {
            closeSession();
        }
    }

  private:
    // Resultado de um pedido do portal. Chega depois, por sinal, quando a pessoa decide.
    struct Reply {
        bool arrived = false;
        bool ignored = false; // sem resposta: o portal caiu, travou ou fechou a sessão
        std::uint32_t code = 2;
        std::string session;
        std::uint32_t devices = 0;
        std::uint32_t node = 0;
        std::uint32_t sourceType = 0;
        std::string mappingId;
        std::string token;
        std::size_t streams = 0;
    };

    [[nodiscard]] bool stopped() const { return owner_.stopping_; }
    [[nodiscard]] bool waiting() const { return !stopped() && !revoked_ && !lost_; }

    // Sem isto, a queda do portal deixaria a pessoa esperando uma janela que não existe mais.
    void watchPortal() {
        sd_bus_slot* raw = nullptr;
        sd_bus_add_match(bus_.get(), &raw,
                         "type='signal',sender='org.freedesktop.DBus',member='NameOwnerChanged',"
                         "arg0='org.freedesktop.portal.Desktop'",
                         onOwnerChanged, &lost_);
        ownership_.reset(raw);
    }

    // Aberto pelo menu, o ambiente já sabe quem somos. Por um terminal ou como serviço, não, e a
    // autorização e o lugar da tela lembrados de um jeito não valeriam no outro. Um portal antigo
    // não conhece este pedido, e a recusa não muda nada.
    void introduce() {
        const dbus::Message message =
            dbus::newCall(bus_.get(), kService, kPath, kRegistry, "Register");
        sd_bus_message_append(message.get(), "s", kAppId);
        {
            const dbus::Options none(message.get());
        }
        bool ignored = false;
        (void)call(message.get(), kShortWait, ignored);
    }

    static int onOwnerChanged(sd_bus_message* message, void* context, sd_bus_error* /*error*/) {
        const char* before = "";
        sd_bus_message_read(message, "sss", nullptr, &before, nullptr);
        // Sem dono anterior, é só o portal começando.
        if (*before != '\0') *static_cast<bool*>(context) = true;
        return 0;
    }

    void fail(Reason reason) {
        if (!stopped()) events_.failed(reason);
    }

    // Processa o que já chegou ou, se não há nada, espera o barramento ou o pedido de parada. Nunca
    // faz as duas coisas: quem chamou precisa ver o que mudou antes de esperar de novo.
    void step() {
        bool changed = false;
        while (sd_bus_process(bus_.get(), nullptr) > 0) changed = true;
        if (sd_bus_is_open(bus_.get()) <= 0) {
            revoked_ = true;
            return;
        }
        if (changed) return;
        std::array<pollfd, 2> set{
            {{sd_bus_get_fd(bus_.get()), static_cast<short>(sd_bus_get_events(bus_.get())), 0},
             {owner_.wake_.get(), POLLIN, 0}}};
        poll(set.data(), set.size(), 1000);
        std::uint64_t count = 0;
        if (set[1].revents != 0) (void)!::read(owner_.wake_.get(), &count, sizeof count);
    }

    // Faz um pedido cujo resultado chega por sinal. A assinatura vem antes da chamada para que
    // uma resposta imediata não se perca.
    Reply request(const char* interface, const char* member,
                  const std::function<void(sd_bus_message*, const std::string& token)>& fill) {
        const std::string token = "md" + toHex(randomBytes(8));
        Reply reply;
        const char* unique = nullptr;
        if (sd_bus_get_unique_name(bus_.get(), &unique) < 0) {
            // O barramento aceitou a conexão e a desfez, por estar no limite ou saindo.
            reply.ignored = true;
            return reply;
        }
        std::string sender(unique + 1);
        for (char& c : sender) {
            if (c == '.') c = '_';
        }
        const std::string path =
            std::format("/org/freedesktop/portal/desktop/request/{}/{}", sender, token);
        sd_bus_slot* raw = nullptr;
        sd_bus_match_signal(bus_.get(), &raw, kService, path.c_str(),
                            "org.freedesktop.portal.Request", "Response", onResponse, &reply);
        const dbus::Slot slot(raw);
        const dbus::Message message = dbus::newCall(bus_.get(), kService, kPath, interface, member);
        fill(message.get(), token);
        if (!call(message.get(), kLongWait, reply.ignored)) return reply;
        // Sem prazo: a pessoa pode demorar para responder à janela do sistema.
        while (!reply.arrived && waiting()) step();
        reply.ignored = !reply.arrived;
        return reply;
    }

    // Resposta direta de uma chamada.
    struct Answer {
        dbus::Message message;
        bool arrived = false;
    };

    // Chama o portal sem ficar preso a ele: enquanto espera, o pedido de parada é atendido.
    // `ignored` diz que não houve resposta, o que é diferente de uma recusa.
    dbus::Message call(sd_bus_message* message, Micros limit, bool& ignored) {
        Answer answer;
        sd_bus_slot* raw = nullptr;
        sd_bus_call_async(bus_.get(), &raw, message, onAnswer, &answer,
                          static_cast<std::uint64_t>(limit.count()));
        const dbus::Slot slot(raw);
        while (!answer.arrived && waiting()) step();
        const sd_bus_error* error =
            answer.message ? sd_bus_message_get_error(answer.message.get()) : nullptr;
        ignored = !answer.arrived || sd_bus_error_get_errno(error) == ETIMEDOUT;
        if (error == nullptr) return std::move(answer.message);
        log::debug("portal", "{} falhou: {}", sd_bus_message_get_member(message), error->name);
        return {};
    }

    static int onAnswer(sd_bus_message* message, void* context, sd_bus_error* /*error*/) {
        auto& answer = *static_cast<Answer*>(context);
        answer.arrived = true;
        answer.message.reset(sd_bus_message_ref(message));
        // Com zero, um prazo que vence não conta como mudança, e step() ainda esperaria um segundo.
        return 1;
    }

    static int onResponse(sd_bus_message* message, void* context, sd_bus_error* /*error*/) {
        auto& reply = *static_cast<Reply*>(context);
        reply.arrived = true;
        sd_bus_message_read(message, "u", &reply.code);
        dbus::forEachOption(message, [&](std::string_view key, const char* type) {
            if (key == "session_handle") reply.session = dbus::readText(message, type);
            if (key == "devices") reply.devices = dbus::readNumber(message, type);
            if (key == "restore_token") reply.token = dbus::readText(message, type);
            if (key == "streams" && std::strcmp(type, "a(ua{sv})") == 0) {
                readStreams(message, reply);
            }
        });
        return 0;
    }

    static void readStreams(sd_bus_message* message, Reply& reply) {
        sd_bus_message_enter_container(message, 'a', "(ua{sv})");
        while (sd_bus_message_enter_container(message, 'r', "ua{sv}") > 0) {
            ++reply.streams;
            sd_bus_message_read(message, "u", &reply.node);
            dbus::forEachOption(message, [&](std::string_view key, const char* type) {
                if (key == "source_type") reply.sourceType = dbus::readNumber(message, type);
                if (key == "mapping_id") reply.mappingId = dbus::readText(message, type);
            });
            sd_bus_message_exit_container(message);
        }
        sd_bus_message_exit_container(message);
    }

    static Reason reasonOf(const Reply& reply) {
        if (reply.ignored) return Reason::Internal;
        if (!reply.arrived) return Reason::Unsupported;
        return reply.code == 1 ? Reason::PermissionDenied : Reason::Internal;
    }

    // O portal só aceita estas opções no primeiro pedido de cada tipo de sessão.
    void addMemory(dbus::Options& options) const {
        if (!request_.remember) return;
        options.number("persist_mode", kPersistUntilRevoked);
        if (!request_.token.empty()) options.text("restore_token", request_.token);
    }

    Reason negotiate(ScreenGrant& grant) {
        const char* interface = request_.touch ? kRemoteDesktop : kScreenCast;
        const Reply created =
            request(interface, "CreateSession", [](sd_bus_message* m, const std::string& token) {
                dbus::Options(m).text("handle_token", token).text("session_handle_token", token);
            });
        if (created.code != 0 || created.session.empty()) return reasonOf(created);
        session_ = created.session;
        sd_bus_slot* raw = nullptr;
        sd_bus_match_signal(bus_.get(), &raw, kService, session_.c_str(),
                            "org.freedesktop.portal.Session", "Closed", onClosed, &revoked_);
        closed_.reset(raw);

        if (request_.touch) {
            const Reply devices = request(
                kRemoteDesktop, "SelectDevices", [&](sd_bus_message* m, const std::string& token) {
                    sd_bus_message_append(m, "o", session_.c_str());
                    // Só toque; o teclado nunca é pedido. O Mutter até a versão 50 não
                    // cria o dispositivo de toque sem o ponteiro. Ele é pedido ali, mas o
                    // EisTouch continua se ligando apenas ao toque.
                    const std::uint32_t types =
                        runningOn("GNOME") ? kTouchDevice | kPointerDevice : kTouchDevice;
                    dbus::Options options(m);
                    options.text("handle_token", token).number("types", types);
                    addMemory(options);
                });
            if (devices.code != 0) return reasonOf(devices);
        }
        const Reply sources =
            request(kScreenCast, "SelectSources", [&](sd_bus_message* m, const std::string& token) {
                sd_bus_message_append(m, "o", session_.c_str());
                dbus::Options options(m);
                options.text("handle_token", token)
                    .number("types", kVirtualSource)
                    .number("cursor_mode", kCursorEmbedded)
                    .flag("multiple", false);
                if (!request_.touch) addMemory(options);
            });
        if (sources.code != 0) return reasonOf(sources);
        const Reply started =
            request(interface, "Start", [&](sd_bus_message* m, const std::string& token) {
                sd_bus_message_append(m, "os", session_.c_str(), "");
                dbus::Options(m).text("handle_token", token);
            });
        if (started.code != 0) return reasonOf(started);
        // Alguns ambientes devolvem um monitor físico quando não sabem criar o virtual. Transmitir
        // isso exporia a tela real da pessoa.
        if (started.streams != 1 || started.sourceType != kVirtualSource) {
            log::warn("portal", "o ambiente não criou uma saída virtual (tipo {})",
                      started.sourceType);
            return Reason::Unsupported;
        }
        grant.node = started.node;
        grant.mappingId = started.mappingId;
        grant.token = started.token;
        if (request_.touch && (started.devices & kTouchDevice) != 0 && !grant.mappingId.empty()) {
            grant.eis = connectToTouch();
        }
        return stopped() ? Reason::UserRequest : Reason::None;
    }

    UniqueFd connectToTouch() {
        const dbus::Message message =
            dbus::newCall(bus_.get(), kService, kPath, kRemoteDesktop, "ConnectToEIS");
        sd_bus_message_append(message.get(), "o", session_.c_str());
        {
            const dbus::Options none(message.get());
        }
        bool ignored = false;
        const dbus::Message reply = call(message.get(), kShortWait, ignored);
        int fd = -1;
        if (!reply || sd_bus_message_read(reply.get(), "h", &fd) < 0) return {};
        // O descritor pertence à mensagem; a cópia sobrevive a ela.
        return UniqueFd(fcntl(fd, F_DUPFD_CLOEXEC, 3));
    }

    static int onClosed(sd_bus_message* /*message*/, void* context, sd_bus_error* /*error*/) {
        *static_cast<bool*>(context) = true;
        return 0;
    }

    void closeSession() {
        closed_.reset();
        if (session_.empty()) return;
        const dbus::Message message = dbus::newCall(bus_.get(), kService, session_.c_str(),
                                                    "org.freedesktop.portal.Session", "Close");
        if (!dbus::call(bus_.get(), message.get(), kCloseWaitUs)) closeOrphan();
        session_.clear();
    }

    // Um portal que reiniciou não conhece a sessão, mas quem criou a tela para ele continua de pé.
    // Sem este pedido direto, ela sobraria na área de trabalho até a pessoa sair da conta.
    void closeOrphan() {
        char** names = nullptr;
        sd_bus_list_names(bus_.get(), &names, nullptr);
        for (char** name = names; name != nullptr && *name != nullptr; ++name) {
            if (std::string_view(*name).starts_with("org.freedesktop.impl.portal.desktop.")) {
                const dbus::Message message =
                    dbus::newCall(bus_.get(), *name, session_.c_str(),
                                  "org.freedesktop.impl.portal.Session", "Close");
                (void)dbus::call(bus_.get(), message.get(), kCloseWaitUs);
            }
            std::free(*name);
        }
        std::free(static_cast<void*>(names));
    }

    PortalSession& owner_;
    const Events& events_;
    ScreenRequest request_;
    dbus::Bus bus_;
    dbus::Slot closed_;
    dbus::Slot ownership_;
    std::string session_;
    bool revoked_ = false; // o ambiente encerrou a sessão
    bool lost_ = false;    // o portal caiu
};

PortalSession::PortalSession(ScreenRequest request, Events events)
    : events_(std::move(events)), wake_(eventfd(0, EFD_CLOEXEC)),
      thread_([this, request = std::move(request)]() mutable {
          Worker(*this, std::move(request)).run();
      }) {}

PortalSession::~PortalSession() {
    stopping_ = true;
    const std::uint64_t one = 1;
    (void)!::write(wake_.get(), &one, sizeof one);
    thread_.join();
}

} // namespace md
