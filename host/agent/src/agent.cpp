// Comandos das interfaces viram chamadas do motor, e cada mudança de estado volta a elas.
#include "agent.hpp"

#include <algorithm>
#include <iterator>
#include <map>
#include <set>
#include <stdexcept>
#include <utility>

#include <nlohmann/json.hpp>

#include "md/core/log.hpp"
#include "md/core/messages.hpp"
#include "md/system/diagnostics.hpp"
#include "md/system/vault.hpp"

namespace md {
namespace {

using nlohmann::json;

constexpr const char* kSettingsFile = "settings.json";
constexpr const char* kTrustedFile = "trusted.json";
constexpr Micros kNetworkInterval{3'000'000};
constexpr Micros kLevelInterval{100'000};
constexpr Micros kStateInterval{50'000};
// Tolerância para a interface reabrir antes de toque, microfone e câmera ficarem em pausa.
constexpr Micros kIndicatorGrace{5'000'000};
// Tempo em que o computador fica visível para a descoberta depois de um pedido.
constexpr Micros kAnnounceWindow{120'000'000};
// Para os aparelhos serem avisados antes de o computador dormir.
constexpr Millis kFarewell{800};

// Pedido malformado: a interface recebe o motivo, e nada muda.
struct InvalidRequest : std::runtime_error {
    using std::runtime_error::runtime_error;
};

template <class T>
T required(const json& arguments, const char* key) {
    const auto found = arguments.find(key);
    if (found == arguments.end()) throw InvalidRequest(std::string("falta ") + key);
    try {
        return found->get<T>();
    } catch (const json::exception&) {
        throw InvalidRequest(std::string("valor inválido em ") + key);
    }
}

template <class T>
T parsed(std::optional<T> value, const char* key) {
    if (!value) throw InvalidRequest(std::string("valor inválido em ") + key);
    return *value;
}

bool active(const SessionSnapshot& session) {
    return session.phase != HostPhase::Idle;
}

std::string dump(const json& value) {
    return value.dump(-1, ' ', false, json::error_handler_t::replace);
}

std::string_view toString(CheckResult result) {
    switch (result) {
    case CheckResult::Ok: return "ok";
    case CheckResult::Warning: return "warning";
    case CheckResult::Missing: return "missing";
    }
    return "missing";
}

} // namespace

Agent::Agent(std::unique_ptr<ipc::Server>& server, std::function<void()> quit)
    : server_(server), quit_(std::move(quit)) {
    Identity identity = loadIdentity();
    HostSettings settings = loadSettings(identity.fingerprint());
    computer_.setRememberScreen(settings.rememberScreen);
    // Sem cofre, a impressão digital muda a cada execução e os vínculos antigos não serviriam.
    engine_ = std::make_unique<HostEngine>(HostEngine::Config{
        std::move(identity), ephemeral_ ? "[]" : storage_.read(kTrustedFile),
        [this](const std::string& content) {
            // Só depois: a lista fica travada até esta gravação terminar.
            executor_.post([this] { applyCable(); });
            return ephemeral_ || storage_.write(kTrustedFile, content);
        },
        std::move(settings), [this](std::int32_t number) { return computer_.platform(number); },
        [this](const HostSettings& changed) { storage_.write(kSettingsFile, toJson(changed)); },
        [this](const HostSnapshot& snapshot) { engineChanged(snapshot); },
        [this](std::int32_t number) { computer_.forget(number); }});
    UsbHost::Events cable;
    cable.connected = [this](std::unique_ptr<ByteChannel> channel, const CableDevice& device,
                             bool asked) {
        if (presence_ != Presence::Here) {
            // Bloqueado, o computador dispensa quem chega.
            const std::lock_guard lock(snapshotMutex_);
            recalled_.push_back(device);
        }
        engine_->accept({.channel = std::move(channel),
                         .route = RouteKind::Usb,
                         .origin = portOf(device),
                         .invited = asked});
    };
    cable.changed = [this](const std::vector<CableDevice>& devices) { cableChanged(devices); };
    usb_ = std::make_unique<UsbHost>(std::move(cable), toHex(engine_->fingerprint()));
    applyCable();
    watch_ = std::make_unique<SessionWatch>([this](Presence now) { presenceChanged(now); });
    executor_.post([this] {
        watchNetwork();
        publishLevel();
    });
}

Agent::~Agent() {
    // Primeiro tudo o que gera trabalho; o motor sai por último e desfaz tela e dispositivos.
    watch_.reset();
    slow_.stop();
    executor_.stop();
    tone_.reset();
    announcement_.reset();
    listener_.reset();
    usb_.reset();
    engine_.reset();
}

Identity Agent::loadIdentity() {
    vault::Loaded loaded = vault::load();
    if (loaded.identity) return std::move(*loaded.identity);
    Identity created = *Identity::create();
    if (loaded.status == vault::Status::Missing && vault::store(created)) return created;
    log::warn("agente", "sem cofre de senhas; os pareamentos valem só até o agente fechar");
    ephemeral_ = true;
    return created;
}

HostSettings Agent::loadSettings(const Fingerprint& id) const {
    HostSettings settings = settingsFromJson(storage_.read(kSettingsFile));
    // Um nome neutro evita divulgar na rede o nome da pessoa ou da máquina.
    if (settings.displayName.empty()) {
        settings.displayName = "MultiDisplay-" + toHex(BytesView(id).first(2));
    }
    return settings;
}

// ---- Pedidos das interfaces ----

void Agent::handle(ipc::Server::ClientId client, std::string message) {
    executor_.post([this, client, message = std::move(message)] { execute(client, message); });
}

void Agent::reply(ipc::Server::ClientId client, const json& message) {
    server_->send(client, dump(message));
}

// Diagnóstico e métricas demoram e respondem depois, sem segurar os outros comandos.
void Agent::execute(ipc::Server::ClientId client, const std::string& message) {
    const json request = json::parse(message, nullptr, false);
    if (!request.is_object()) return;
    const json id = request.value("id", json());
    try {
        const auto command = required<std::string>(request, "command");
        if (command == "diagnose") {
            return answerLater(client, id, [] {
                json checks = json::array();
                for (const SystemCheck& check : diagnoseSystem()) {
                    checks.push_back({{"id", check.id},
                                      {"title", check.title},
                                      {"result", toString(check.result)},
                                      {"detail", check.detail},
                                      {"fix", check.fix}});
                }
                return checks;
            });
        }
        if (command == "metrics") {
            const auto connected = [](const DeviceRow& row) { return inSession(row.status); };
            // Sem ninguém conectado não há o que relatar, e isso não é um erro.
            if (!request.contains("device") && std::ranges::none_of(devices(), connected)) {
                return reply(client, {{"id", id}, {"ok", true}, {"result", nullptr}});
            }
            return answerLater(client, id, [session = sessionFor(request)] {
                const std::string report = session->exportMetrics();
                return report.empty() ? json() : json::parse(report);
            });
        }
        if (command == "subscribe") {
            server_->subscribe(client, request.contains("indicator") &&
                                           required<bool>(request, "indicator"));
            updateWatched();
        }
        reply(client, {{"id", id}, {"ok", true}, {"result", run(command, request)}});
    } catch (const InvalidRequest& error) {
        reply(client, {{"id", id}, {"ok", false}, {"error", error.what()}});
    }
}

void Agent::answerLater(ipc::Server::ClientId client, const json& id, std::function<json()> work) {
    slow_.post([this, client, id, work = std::move(work)] {
        reply(client, {{"id", id}, {"ok", true}, {"result", work()}});
    });
}

std::vector<DeviceRow> Agent::devices() const {
    HostSnapshot snapshot;
    std::vector<CableDevice> cable;
    {
        const std::lock_guard lock(snapshotMutex_);
        snapshot = snapshot_;
        cable = cable_;
    }
    return listDevices(engine_->trustedDevices(), engine_->settings(), snapshot, cable);
}

// O aparelho de que o pedido fala, pela chave ou pelo número. Sem dizer qual, vale o único que serve.
DeviceRow Agent::choose(const json& arguments,
                        const std::function<bool(const DeviceRow&)>& serves) const {
    std::vector<DeviceRow> rows = devices();
    if (const auto wanted = arguments.find("device"); wanted != arguments.end()) {
        const auto found = std::ranges::find_if(rows, [&](const DeviceRow& row) {
            return wanted->is_number() ? *wanted == row.number && row.number != 0
                                       : *wanted == row.key || *wanted == row.port;
        });
        if (found == rows.end()) throw InvalidRequest("esse aparelho não está na lista");
        return std::move(*found);
    }
    std::erase_if(rows, [&](const DeviceRow& row) { return !serves(row); });
    if (rows.empty()) throw InvalidRequest("nenhum aparelho para isso no momento");
    if (rows.size() > 1) {
        throw InvalidRequest("há mais de um aparelho; diga qual com device=<número ou chave>");
    }
    return std::move(rows.front());
}

std::shared_ptr<HostSession> Agent::sessionFor(const json& arguments) const {
    const DeviceRow row =
        choose(arguments, [](const DeviceRow& each) { return inSession(each.status); });
    const auto id = fingerprintFromHex(row.key);
    auto session = id && inSession(row.status) ? engine_->session(*id) : nullptr;
    if (!session) throw InvalidRequest("esse aparelho não está conectado");
    return session;
}

// Um aparelho novo no cabo também precisa parear; os conhecidos não perguntam nada.
void Agent::connect(const json& arguments) {
    const auto reachable = [](const DeviceRow& row) {
        return !inSession(row.status) && (!row.port.empty() || row.nearby);
    };
    // Ninguém à vista: o primeiro que for ligado ao cabo.
    if (!arguments.contains("device") && std::ranges::none_of(devices(), reachable)) {
        if (!usb_->available()) throw InvalidRequest("o USB não está disponível");
        return usb_->connectFirst();
    }
    const DeviceRow row = choose(arguments, reachable);
    if (inSession(row.status)) return;
    if (!row.port.empty()) {
        engine_->cancel(row.port); // a tentativa anterior e o motivo dela
        usb_->connect(row.port.substr(row.port.find(':') + 1));
    } else if (row.nearby) {
        engine_->invite(*fingerprintFromHex(row.key));
    } else {
        throw InvalidRequest("esse aparelho não está no cabo nem por perto");
    }
}

void Agent::cancel(const json& arguments) {
    usb_->cancelFirst();
    const auto pending = [](const DeviceRow& row) {
        return row.status == DeviceStatus::Switching || row.status == DeviceStatus::WaitingApp ||
               row.status == DeviceStatus::Opening;
    };
    if (!arguments.contains("device") && std::ranges::none_of(devices(), pending)) return;
    const DeviceRow row = choose(arguments, pending);
    if (!row.port.empty()) {
        usb_->cancel(row.port.substr(row.port.find(':') + 1));
        engine_->cancel(row.port);
    }
    const auto id = fingerprintFromHex(row.key);
    const auto session = id && !inSession(row.status) ? engine_->session(*id) : nullptr;
    if (session) session->end(Reason::UserRequest);
}

void Agent::arrange(const json& arguments) {
    const auto scale = required<double>(arguments, "scale");
    if (!(scale >= 1.0 && scale <= 3.0)) throw InvalidRequest("valor inválido em scale");
    Spot spot;
    spot.side = parsed(sideFromString(required<std::string>(arguments, "side")), "side");
    if (arguments.contains("align")) {
        spot.align = parsed(alignFromString(required<std::string>(arguments, "align")), "align");
    }
    if (arguments.contains("shift")) spot.shift = required<double>(arguments, "shift");
    if (arguments.contains("neighbor"))
        spot.neighbor = required<std::string>(arguments, "neighbor");
    sessionFor(arguments)->arrange({scale, std::move(spot)});
}

json Agent::run(const std::string& command, const json& arguments) {
    const auto feature = [&] {
        return parsed(featureFromString(required<std::string>(arguments, "feature")), "feature");
    };
    const auto paired = [&] {
        const auto id = fingerprintFromHex(
            choose(arguments, [](const DeviceRow& row) { return row.paired; }).key);
        if (!id) throw InvalidRequest("esse aparelho não está pareado");
        return *id;
    };
    if (command == "state" || command == "subscribe") return state();
    if (command == "connect") {
        connect(arguments);
    } else if (command == "cancel") {
        cancel(arguments);
    } else if (command == "open_pairing") {
        applyNetwork();
        if (!listener_) throw InvalidRequest("escolha a rede local antes de parear");
        engine_->openPairing(listener_->endpoint());
        announce();
    } else if (command == "close_pairing") {
        engine_->closePairing();
        stopAnnouncing();
    } else if (command == "answer_pairing") {
        engine_->answerPairing(required<bool>(arguments, "accepted"));
    } else if (command == "disconnect") {
        sessionFor(arguments)->end(Reason::UserRequest);
    } else if (command == "set_feature") {
        const Feature chosen = feature();
        const bool on = required<bool>(arguments, "on");
        const auto session = sessionFor(arguments);
        if (on) allowCommand(chosen);
        session->setFeature(chosen, on);
    } else if (command == "answer_approval") {
        const Feature chosen = feature();
        const bool approved = required<bool>(arguments, "approved");
        const auto session = sessionFor(arguments);
        if (approved) allowCommand(chosen);
        session->answerApproval(chosen, approved);
    } else if (command == "stop_sharing") {
        engine_->stopSharing();
    } else if (command == "set_profile") {
        sessionFor(arguments)->setProfile(parsed(
            qualityProfileFromString(required<std::string>(arguments, "profile")), "profile"));
    } else if (command == "set_orientation") {
        sessionFor(arguments)->setOrientation(parsed(
            orientationFromString(required<std::string>(arguments, "orientation")), "orientation"));
    } else if (command == "set_camera") {
        const auto height = required<int>(arguments, "maxHeight");
        if (height != 720 && height != 1080) throw InvalidRequest("valor inválido em maxHeight");
        const bool front = required<bool>(arguments, "front");
        sessionFor(arguments)->setCamera(front, height);
    } else if (command == "arrange") {
        arrange(arguments);
    } else if (command == "ask_again") {
        engine_->askAgain(paired());
    } else if (command == "forget") {
        engine_->forget(paired());
    } else if (command == "set_settings") {
        changeSettings(arguments);
    } else if (command == "open_display_settings") {
        return openDisplaySettings();
    } else if (command == "test_tone") {
        const DeviceRow row =
            choose(arguments, [](const DeviceRow& each) { return inSession(each.status); });
        std::string speakers;
        {
            const std::lock_guard lock(snapshotMutex_);
            const auto session =
                std::ranges::find(snapshot_.sessions, row.key, &SessionSnapshot::deviceId);
            if (session != snapshot_.sessions.end()) speakers = session->abilities.speakers.node;
        }
        if (speakers.empty()) throw InvalidRequest("esse aparelho não está conectado");
        tone_ = TestTone::play(speakers);
        if (!tone_) throw InvalidRequest("o serviço de som não está em execução");
        // Sem cancelar o prazo do toque anterior, ele encerraria este no meio.
        executor_.cancel(toneTimer_);
        toneTimer_ = executor_.postAfter(Micros{2'500'000}, [this] { tone_.reset(); });
    } else if (command == "quit") {
        quit_();
    } else {
        throw InvalidRequest("comando desconhecido");
    }
    return nullptr;
}

void Agent::changeSettings(const json& arguments) {
    // Tudo é conferido antes de qualquer alteração.
    HostSettings next = engine_->settings();
    if (arguments.contains("displayName")) {
        next.displayName = msg::sanitizeLabel(required<std::string>(arguments, "displayName"));
        if (next.displayName.empty()) throw InvalidRequest("valor inválido em displayName");
    }
    if (arguments.contains("maxShortSide")) {
        next.maxShortSide = required<int>(arguments, "maxShortSide");
        if (next.maxShortSide != 800 && next.maxShortSide != 1200 && next.maxShortSide != 1600) {
            throw InvalidRequest("valor inválido em maxShortSide");
        }
    }
    if (arguments.contains("networkInterface")) {
        next.networkInterface = required<std::string>(arguments, "networkInterface");
        interfaces_ = lanInterfaces();
        if (!next.networkInterface.empty() &&
            std::ranges::find(interfaces_, next.networkInterface, &LanInterface::name) ==
                interfaces_.end()) {
            throw InvalidRequest("valor inválido em networkInterface");
        }
    }
    for (const auto& [key, field] : {std::pair{"touchWithScreen", &HostSettings::touchWithScreen},
                                     std::pair{"startScreen", &HostSettings::startScreen},
                                     std::pair{"rememberScreen", &HostSettings::rememberScreen},
                                     std::pair{"usbAutomatic", &HostSettings::usbAutomatic}}) {
        if (arguments.contains(key)) next.*field = required<bool>(arguments, key);
    }
    engine_->updateSettings([&](HostSettings& current) {
        // As preferências por aparelho pertencem ao motor e podem ter mudado nesse meio-tempo.
        next.devices = std::move(current.devices);
        current = next;
    });
    applyCable();
    computer_.setRememberScreen(next.rememberScreen);
    applyNetwork();
}

// ---- Cabo ----

void Agent::cableChanged(const std::vector<CableDevice>& devices) {
    std::vector<CableDevice> gone;
    {
        const std::lock_guard lock(snapshotMutex_);
        gone = std::exchange(cable_, devices);
    }
    // Quem saiu do cabo leva junto o motivo da última falha.
    for (const CableDevice& device : gone) {
        if (std::ranges::find(devices, device.id, &CableDevice::id) == devices.end()) {
            engine_->cancel(portOf(device));
        }
    }
    publish();
}

// É a sessão que liga a marca do cabo a um aparelho pareado. Com ela, ele tem uma linha só na lista
// e pode ser chamado sozinho da próxima vez.
void Agent::rememberCables() {
    std::map<std::string, std::string> marks; // por aparelho
    {
        const std::lock_guard lock(snapshotMutex_);
        for (const SessionSnapshot& session : snapshot_.sessions) {
            if (session.phase != HostPhase::Connected || session.origin.empty()) continue;
            const auto port = std::ranges::find(cable_, session.origin, portOf);
            if (port != cable_.end() && !port->mark.empty()) marks[session.deviceId] = port->mark;
        }
    }
    const auto known = engine_->settings().devices;
    std::erase_if(marks, [&](const auto& item) {
        const auto found = known.find(item.first);
        return found == known.end() || found->second.cable == item.second;
    });
    if (marks.empty()) return;
    engine_->updateSettings([&](HostSettings& settings) {
        for (const auto& [id, mark] : marks) {
            // Um aparelho que perdeu a identidade volta como outro, e a marca é do mais novo.
            for (auto& [other, preferences] : settings.devices) {
                if (preferences.cable == mark) preferences.cable.clear();
            }
            if (const auto device = settings.devices.find(id); device != settings.devices.end()) {
                device->second.cable = mark;
            }
        }
    });
    applyCable();
}

// Só quem já se conectou pelo cabo: chamado sozinho, um aparelho novo só ouviria que não está
// pareado.
void Agent::applyCable() {
    const HostSettings settings = engine_->settings();
    std::set<std::string> marks;
    if (settings.usbAutomatic) {
        for (const TrustedPeer& peer : engine_->trustedDevices()) {
            const auto known = settings.devices.find(toHex(peer.id));
            if (known != settings.devices.end() && !known->second.cable.empty()) {
                marks.insert(known->second.cable);
            }
        }
    }
    usb_->setAutomatic(std::move(marks));
}

// ---- Rede local ----

void Agent::watchNetwork() {
    applyNetwork();
    executor_.postAfter(kNetworkInterval, [this] { watchNetwork(); });
}

void Agent::applyNetwork() {
    const std::string wanted = engine_->settings().networkInterface;
    std::vector<LanInterface> interfaces = lanInterfaces();
    const auto found = std::ranges::find(interfaces, wanted, &LanInterface::name);
    const std::string address = found != interfaces.end() ? found->address : "";
    const std::string current = network_ ? network_->address : "";
    const bool changed = interfaces.size() != interfaces_.size() ||
                         !std::ranges::equal(interfaces, interfaces_, {}, &LanInterface::address,
                                             &LanInterface::address);
    interfaces_ = std::move(interfaces);
    const bool moved = address != current || (network_ && network_->name != wanted);
    if (!moved) {
        if (changed) publish();
        return;
    }
    announcement_.reset();
    listener_.reset();
    network_.reset();
    // Sem a porta, quem está por perto não teria como atender a um convite.
    engine_->cancel({});
    bool inviting = false;
    {
        const std::lock_guard lock(snapshotMutex_);
        inviting = !snapshot_.pairing.uri.empty();
    }
    // O QR Code na tela ensina o endereço que acabou de sair. Outro, só se a pessoa pedir.
    if (inviting) engine_->closePairing();
    if (!address.empty()) {
        network_ = *std::ranges::find(interfaces_, wanted, &LanInterface::name);
        const auto accept = [this, address](std::unique_ptr<ByteChannel> channel,
                                            const std::string& peer) {
            engine_->accept({std::move(channel), RouteKind::Lan, address, peer});
        };
        listener_ = TcpListener::open({address, kPort}, wanted, accept);
        // Porta ocupada por outro programa: o QR Code e o anúncio informam a que for obtida.
        if (!listener_) listener_ = TcpListener::open({address, 0}, wanted, accept);
        if (!listener_) network_.reset();
    }
    publish();
}

void Agent::announce() {
    announcement_ = ServiceAnnouncement::publish(network_->name, engine_->settings().displayName,
                                                 listener_->endpoint().port, {{"v", "1"}});
    executor_.cancel(announcementTimer_);
    announcementTimer_ = executor_.postAfter(kAnnounceWindow, [this] { stopAnnouncing(); });
}

void Agent::stopAnnouncing() {
    executor_.cancel(announcementTimer_);
    if (!announcement_) return;
    announcement_.reset();
    publish();
}

// ---- Bloqueio e estado ----

void Agent::presenceChanged(Presence presence) {
    presence_ = presence;
    const auto nobody = [this] { return std::ranges::none_of(snapshot_.sessions, active); };
    // Falso enquanto a porta está em uso.
    const auto unused = [this](const CableDevice& device) {
        return std::ranges::none_of(snapshot_.sessions, [&](const SessionSnapshot& session) {
            return active(session) && session.origin == portOf(device);
        });
    };
    if (presence == Presence::Away) {
        const std::lock_guard lock(snapshotMutex_);
        std::ranges::remove_copy_if(cable_, std::back_inserter(recalled_), unused);
    }
    engine_->setPresence(presence);
    if (presence == Presence::Away) {
        std::unique_lock lock(snapshotMutex_);
        snapshotChanged_.wait_for(lock, kFarewell, nobody);
    }
    if (presence == Presence::Here) {
        // Pela rede, o aparelho volta sozinho. No cabo, é o computador quem chama.
        std::vector<CableDevice> back;
        {
            const std::lock_guard lock(snapshotMutex_);
            std::ranges::copy_if(recalled_, std::back_inserter(back), unused);
            recalled_.clear();
        }
        usb_->recall(std::move(back));
    }
    publish();
}

void Agent::engineChanged(const HostSnapshot& snapshot) {
    const auto count = [](const HostSnapshot& each) {
        return std::ranges::count_if(each.sessions, active);
    };
    bool arrived = false;
    {
        const std::lock_guard lock(snapshotMutex_);
        arrived = count(snapshot) > count(snapshot_);
        snapshot_ = snapshot;
    }
    snapshotChanged_.notify_all();
    // Conectado quem se esperava, ninguém mais precisa achar este PC.
    if (arrived && !snapshot.pairing.open) executor_.post([this] { stopAnnouncing(); });
    executor_.post([this] { rememberCables(); });
    publish();
}

// Sempre o estado inteiro: uma interface que acabou de abrir não precisa saber o que veio antes.
json Agent::state() const {
    HostSnapshot snapshot;
    std::vector<CableDevice> cable;
    {
        const std::lock_guard lock(snapshotMutex_);
        snapshot = snapshot_;
        cable = cable_;
    }
    const HostSettings settings = engine_->settings();
    json result = json::parse(md::toJson(snapshot, SteadyClock::instance().now()));
    for (json& session : result["sessions"]) {
        session["cameraReachesAll"] =
            Computer::cameraReachesAll(session["number"].get<std::int32_t>());
    }
    json devices = json::array();
    for (const DeviceRow& row : listDevices(engine_->trustedDevices(), settings, snapshot, cable)) {
        devices.push_back({{"key", row.key},
                           {"port", row.port},
                           {"name", row.name},
                           {"number", row.number},
                           {"status", toString(row.status)},
                           {"reason", md::toString(row.reason)},
                           {"nearby", row.nearby},
                           {"paired", row.paired},
                           {"pairedAt", row.pairedAt},
                           {"touchAllowed", row.touchAllowed}});
    }
    json interfaces = json::array();
    for (const LanInterface& item : interfaces_) {
        interfaces.push_back({{"name", item.name},
                              {"address", item.address},
                              {"wireless", item.wireless},
                              {"phone", item.phone}});
    }
    json general = json::parse(md::toJson(settings));
    // As de cada aparelho já estão na sessão dele, e as dos ausentes não interessam a ninguém.
    general.erase("devices");
    result["version"] = MD_VERSION;
    result["system"] = Computer::system();
    result["devices"] = std::move(devices);
    result["settings"] = std::move(general);
    result["interfaces"] = std::move(interfaces);
    result["address"] = listener_ ? listener_->endpoint().toString() : "";
    result["announced"] = announcement_ != nullptr;
    result["usb"] = usb_->available();
    result["locked"] = presence_ != Presence::Here;
    result["ephemeral"] = ephemeral_;
    result["placement"] = Computer::canArrange();
    return result;
}

void Agent::publish() {
    // Várias mudanças seguidas viram um só aviso.
    if (publishing_.exchange(true)) return;
    executor_.postAfter(kStateInterval, [this] {
        publishing_ = false;
        if (server_ && server_->hasSubscribers()) {
            server_->broadcast(dump({{"event", "state"}, {"state", state()}}));
        }
    });
}

// Toque, microfone e câmera marcados só voltam sozinhos com uma interface aberta para mostrá-los, e
// param se ela fechar ou cair. Quem só acompanha o estado não conta, pois não mostra aviso nenhum.
void Agent::updateWatched() {
    const Micros now = executor_.clock().now();
    if (server_ && server_->hasIndicator()) {
        lastWatched_ = now;
        commanded_ = false;
    }
    const bool watched = commanded_ || (lastWatched_ && now - *lastWatched_ <= kIndicatorGrace);
    if (std::exchange(watched_, watched) != watched) engine_->setWatched(watched);
}

// Quem liga um sensor pela linha de comando sabe que não há janela mostrando.
void Agent::allowCommand(Feature feature) {
    if (!isSensitive(feature) || server_->hasIndicator()) return;
    commanded_ = true;
    updateWatched();
}

void Agent::publishLevel() {
    executor_.postAfter(kLevelInterval, [this] { publishLevel(); });
    updateWatched();
    if (!server_ || !server_->hasSubscribers()) return;
    std::vector<std::string> speaking;
    {
        const std::lock_guard lock(snapshotMutex_);
        for (const SessionSnapshot& session : snapshot_.sessions) {
            const FeatureStatus& microphone = session.features[index(Feature::Microphone)];
            if (microphone.state == FeatureState::On) speaking.push_back(session.deviceId);
        }
    }
    for (const std::string& device : speaking) {
        const auto session = engine_->session(*fingerprintFromHex(device));
        if (!session) continue;
        server_->broadcast(
            dump({{"event", "level"}, {"device", device}, {"level", session->microphoneLevel()}}));
    }
}

} // namespace md
