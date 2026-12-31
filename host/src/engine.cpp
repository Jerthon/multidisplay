// O estado só muda na thread do motor. O que vem de outras threads chega por post().
#include "md/host/engine.hpp"

#include <algorithm>
#include <atomic>
#include <future>
#include <set>
#include <thread>
#include <utility>

#include "common.hpp"
#include "md/core/log.hpp"
#include "md/transport/cable_transport.hpp"
#include "md/transport/webrtc_transport.hpp"

namespace md {
namespace {

constexpr std::ptrdiff_t kMaxStrangers = 8;
// Tempo para o aparelho chamado abrir a conexão dele.
constexpr Micros kInvitation{10'000'000};
// Um clique repetido em uma pergunta não pode responder à seguinte.
constexpr Micros kBetweenQuestions{1'000'000};
// Origem de quem chega pela rede.
const std::string kLan;

} // namespace

// As perguntas do pareamento chegam à thread da conexão, e daqui vão ao motor.
class HostEngine::Greeter final : public LinkAuthority,
                                  public std::enable_shared_from_this<Greeter> {
  public:
    Greeter(HostEngine& engine, const Connection& connection, std::weak_ptr<ByteChannel> channel)
        : route(connection.route), origin(connection.origin), invited(connection.invited),
          engine_(engine), channel_(std::move(channel)) {}

    // Quem já virou sessão não tem mais nada aqui: ela ainda vai se despedir.
    void hangUp() {
        const auto channel = channel_.lock();
        if (channel && !done) channel->close();
    }

    const RouteKind route;
    const std::string origin;
    const bool invited;
    std::string name; // de quem está por perto; só o executor usa
    std::atomic<bool> done{false};
    std::atomic<bool> nearby{false}; // é um aparelho pareado que só espera ser chamado
    std::atomic<bool> called{false};
    std::atomic<bool> dropped{false}; // a pessoa desistiu dele
    std::thread thread;

  private:
    [[nodiscard]] bool isTrusted(const Fingerprint& peer) override {
        return engine_.common_->trust.contains(peer);
    }
    [[nodiscard]] bool trust(const Fingerprint& peer, const std::string& peerName) override {
        return engine_.common_->trust.add(peer, peerName);
    }
    void forgotten(const Fingerprint& peer) override { (void)engine_.common_->trust.remove(peer); }
    void askPairing(const std::string& peerName, const std::string& code,
                    std::function<void(bool)> answer) override {
        engine_.ask({shared_from_this(), peerName, code, std::move(answer)});
    }
    void dismissPairing() override { engine_.dismiss(shared_from_this()); }

    HostEngine& engine_;
    // O cabo tem um dono por vez: um canal guardado aqui depois da sessão impediria a conexão
    // seguinte.
    const std::weak_ptr<ByteChannel> channel_;
};

HostEngine::HostEngine(Config config)
    : identity_(std::move(config.identity)),
      common_(std::make_unique<HostCommon>(config.trustedJson, std::move(config.saveTrusted),
                                           std::move(config.settings))),
      platform_(std::move(config.platform)), saveSettings_(std::move(config.saveSettings)),
      changed_(std::move(config.changed)), forgotten_(std::move(config.forgotten)) {
    common_->settingsChanged = [this] {
        post([this] {
            // Sempre a versão mais nova: pedidos simultâneos não podem ser gravados fora de ordem.
            saveSettings_(settings());
            for (const auto& session : sessions()) session->settingsChanged();
            publish();
        });
    };
    common_->sessionChanged = [this](const Fingerprint& device, const SessionSnapshot& changed) {
        post([this, device, changed] { sessionChanged(device, changed); });
    };
    common_->sessionRevoked = [this](const Fingerprint& device) {
        post([this, device] {
            erase(device);
            // Foi desfeito do outro lado, e quem está aqui só sabe se isto for dito.
            snapshot_.failures[kLan] = Reason::Revoked;
            publish();
        });
    };
}

HostEngine::~HostEngine() {
    {
        const std::lock_guard lock(greetersMutex_);
        closing_ = true;
        for (const GreeterPtr& greeter : greeters_) greeter->hangUp();
    }
    for (const GreeterPtr& greeter : greeters_) greeter->thread.join();
    std::promise<void> finished;
    post([&] {
        auto ending = sessions();
        // Todas começam a se despedir ao mesmo tempo, e só depois se espera por cada uma.
        for (const auto& session : ending) session->end(Reason::UserRequest);
        {
            const std::lock_guard lock(sessionsMutex_);
            sessions_.clear();
        }
        for (const auto& session : ending) session->retire();
        // O que elas gravaram ao terminar ainda está na fila.
        post([&] { finished.set_value(); });
    });
    finished.get_future().wait();
    executor_.stop();
}

// ---- Conexões ----

void HostEngine::accept(Connection connection) {
    const std::lock_guard lock(greetersMutex_);
    std::erase_if(greeters_, [](const GreeterPtr& greeter) {
        if (!greeter->done) return false;
        greeter->thread.join();
        return true;
    });
    // O teto impede que alguém na rede esgote as threads com conexões que nunca se apresentam. Quem
    // está por perto já provou quem é, e o cabo tem tantas conexões quantas portas.
    const auto strangers = std::ranges::count_if(greeters_, [](const GreeterPtr& greeter) {
        return greeter->route == RouteKind::Lan && !greeter->nearby;
    });
    if (closing_ || (connection.route == RouteKind::Lan && strangers >= kMaxStrangers)) {
        connection.channel->close();
        return;
    }
    std::shared_ptr<ByteChannel> channel = std::move(connection.channel);
    auto greeter = std::make_shared<Greeter>(*this, connection, channel);
    greeters_.push_back(greeter);
    connection.channel = std::make_unique<SharedChannel>(std::move(channel));
    greeter->thread = std::thread([this, greeter, connection = std::move(connection)]() mutable {
        greet(greeter, connection);
        greeter->done = true;
    });
}

void HostEngine::greet(const GreeterPtr& greeter, Connection& connection) {
    // Quem pareia por uma porta do cabo não abre as outras nem a rede.
    PairingWindow cable{SteadyClock::instance()};
    const bool wired = connection.route == RouteKind::Usb;
    if (wired && connection.invited) cable.open();
    Greeting greeting = receiveDevice(std::move(connection.channel), identity_,
                                      settings().displayName, wired ? cable : window_, *greeter);
    if (!greeting.link) {
        // Só na depuração: qualquer um na rede poderia encher o registro.
        log::debug("host", "conexão não concluída ({})", toString(greeting.reason));
        return fail(greeter, greeting.reason);
    }
    if (greeting.standby) return stand(greeter, greeting);
    Admission& admission = common_->admission;
    const Reason refusal = admission.reserve(greeting.peer, greeting.resume);
    if (refusal != Reason::None) {
        // Quem espera o desbloqueio pergunta de novo a cada poucos segundos, por horas.
        if (refusal != Reason::Locked) {
            log::info("host", "aparelho recusado ({})", toString(refusal));
        }
        greeting.link->send(msg::LinkReject{refusal});
        greeting.link->close();
        return fail(greeter, refusal);
    }
    auto arrival = std::make_shared<Arrival>();
    arrival->peer = greeting.peer;
    arrival->name = std::move(greeting.name);
    arrival->route = connection.route;
    arrival->origin = std::move(connection.origin);
    arrival->resume = greeting.resume;
    if (wired) {
        const Reason failure = enterCable(*greeting.link, Role::Host);
        if (failure != Reason::None) {
            admission.cancel(greeting.peer);
            return fail(greeter, failure);
        }
        auto [link, pending] = greeting.link->release();
        arrival->transport = std::make_unique<CableTransport>(std::move(link), std::move(pending));
    } else {
        arrival->transport = std::make_unique<WebRtcTransport>(
            std::move(greeting.link),
            LanRoute{Role::Host, connection.localAddress, connection.peerAddress});
    }
    post([this, arrival] { adopt(arrival); });
}

// Um aparelho com o aplicativo aberto só diz que está por perto. Quando alguém o chama daqui, é ele
// que abre a conexão da sessão, como se o pedido fosse feito nele.
void HostEngine::stand(const GreeterPtr& greeter, Greeting& greeting) {
    const Fingerprint device = greeting.peer;
    greeter->nearby = true;
    post([this, greeter, device, name = greeting.name] {
        if (!common_->trust.contains(device)) return greeter->hangUp(); // esquecido agora mesmo
        greeter->name = name;
        // Quem caiu e voltou antes de se notar a queda ocupa o próprio lugar.
        if (const auto old = std::exchange(nearby_[device], greeter)) old->hangUp();
        publish();
    });
    keepNearby(*greeting.link, greeter->called);
    if (!greeter->called) post([this, device, greeter] { leave(device, greeter); });
}

void HostEngine::leave(const Fingerprint& device, const GreeterPtr& greeter) {
    const auto found = nearby_.find(device);
    if (found == nearby_.end() || found->second != greeter) return;
    nearby_.erase(found);
    publish();
}

void HostEngine::dismissNearby(const Fingerprint& device) {
    const auto found = nearby_.find(device);
    if (found == nearby_.end()) return;
    found->second->hangUp();
    nearby_.erase(found);
}

void HostEngine::invite(const Fingerprint& device) {
    post([this, device] {
        const auto found = nearby_.find(device);
        if (found == nearby_.end() || found->second->called.exchange(true)) return;
        snapshot_.failures.erase(kLan);
        // Continua na lista até a sessão começar, para não parecer que foi embora.
        executor_.postAfter(kInvitation,
                            [this, device, greeter = found->second] { leave(device, greeter); });
        publish();
    });
}

void HostEngine::cancel(const std::string& origin) {
    {
        const std::lock_guard lock(greetersMutex_);
        for (const GreeterPtr& greeter : greeters_) {
            if (greeter->origin != origin) continue;
            greeter->dropped = true;
            greeter->hangUp();
        }
    }
    post([this, origin] {
        if (snapshot_.failures.erase(origin) != 0) publish();
    });
}

void HostEngine::fail(const GreeterPtr& greeter, Reason reason) {
    // Quem desistiu ou recusou sabe por quê, e quem tenta voltar sozinho não foi chamado daqui.
    const bool silent =
        greeter->dropped || reason == Reason::UserRequest || reason == Reason::Locked;
    post([this, greeter, silent, reason] {
        PairingView& pairing = snapshot_.pairing;
        const bool expected =
            greeter->route == RouteKind::Usb ? greeter->invited : pairing.open || pairing.asking;
        // Tentativas demais fecham a janela; a interface precisa acompanhar.
        if (pairing.open && !window_.isOpen()) hideWindow();
        // Quem nem se apresentou, sem ninguém esperando por ele, é um estranho na rede, como uma
        // varredura de portas. A pessoa não tem o que fazer com esse erro.
        const bool stranger = !expected && reason == Reason::ProtocolError;
        if (!silent && !stranger) snapshot_.failures[greeter->origin] = reason;
        publish();
    });
}

void HostEngine::adopt(const std::shared_ptr<Arrival>& arrival) {
    const Fingerprint& device = arrival->peer;
    // Enquanto o aparelho se apresentava, o vínculo pode ter sido desfeito ou o PC, bloqueado.
    if (!common_->trust.contains(device) || common_->admission.closed(device)) {
        common_->admission.cancel(device);
        return;
    }
    snapshot_.failures.erase(arrival->origin);
    dismissNearby(device);
    // O QR Code já cumpriu o papel dele, a menos que tenha chegado só quem voltou de uma queda ou
    // que outro aparelho ainda espere a resposta.
    const bool asking = snapshot_.pairing.asking && snapshot_.pairing.origin.empty();
    if (arrival->route == RouteKind::Lan && !arrival->resume && !asking) closeWindow();
    sessionOf(device)->adopt(arrival);
    publish();
}

// ---- Sessões ----

std::shared_ptr<HostSession> HostEngine::session(const Fingerprint& device) const {
    const std::lock_guard lock(sessionsMutex_);
    const auto found = sessions_.find(device);
    return found != sessions_.end() ? found->second : nullptr;
}

std::vector<std::shared_ptr<HostSession>> HostEngine::sessions() const {
    const std::lock_guard lock(sessionsMutex_);
    std::vector<std::shared_ptr<HostSession>> all;
    all.reserve(sessions_.size());
    for (const auto& [device, session] : sessions_) all.push_back(session);
    return all;
}

std::shared_ptr<HostSession> HostEngine::sessionOf(const Fingerprint& device) {
    if (auto existing = session(device)) return existing;
    const std::int32_t number = numberOf(device);
    auto created = std::make_shared<HostSession>(*common_, platform_(number), device, number);
    created->setWatched(watched_);
    created->setPresence(presence_);
    const std::lock_guard lock(sessionsMutex_);
    return sessions_[device] = std::move(created);
}

// O menor que estiver livre, e sempre o mesmo: quem escolheu a câmera de um aparelho em um programa
// não pode encontrar nela a imagem de outro.
std::int32_t HostEngine::numberOf(const Fingerprint& device) {
    const std::string id = toHex(device);
    common_->updateSettings([&](HostSettings& settings) {
        std::int32_t& number = settings.devices[id].number;
        if (number != 0) return;
        std::set<std::int32_t> taken;
        for (const auto& [other, preferences] : settings.devices) taken.insert(preferences.number);
        // O zero de quem ainda não tem número está entre os ocupados.
        while (taken.contains(number)) ++number;
    });
    return settings().devices.at(id).number;
}

void HostEngine::sessionChanged(const Fingerprint& device, const SessionSnapshot& changed) {
    // Um aparelho esquecido ainda avisa do próprio fim.
    if (!session(device)) return;
    std::vector<SessionSnapshot>& all = snapshot_.sessions;
    const auto place = std::ranges::lower_bound(all, changed.number, {}, &SessionSnapshot::number);
    if (place != all.end() && place->number == changed.number) {
        *place = changed;
    } else {
        all.insert(place, changed);
    }
    publish();
}

void HostEngine::stopSharing() {
    for (const auto& session : sessions()) session->stopSharing();
}

void HostEngine::askAgain(const Fingerprint& device) {
    common_->trust.decide(device, Feature::Touch, [](Choice& choice) { choice = {}; });
    if (const auto connected = session(device)) connected->setFeature(Feature::Touch, false);
    post([this] { publish(); });
}

void HostEngine::forget(const Fingerprint& device) {
    post([this, device] {
        // Primeiro o acesso: o aparelho não pode voltar enquanto a sessão se desfaz.
        (void)common_->trust.remove(device);
        dismissNearby(device);
        const auto connected = session(device);
        if (!connected) return erase(device);
        connected->end(Reason::Revoked,
                       [this, device] { post([this, device] { erase(device); }); });
    });
}

// Não resta nada sobre o aparelho. Vem depois do fim da sessão, que ainda grava a posição da tela.
void HostEngine::erase(const Fingerprint& device) {
    const std::string id = toHex(device);
    std::int32_t number = 0;
    common_->updateSettings([&](HostSettings& settings) {
        const auto known = settings.devices.extract(id);
        if (known) number = known.mapped().number;
    });
    const std::shared_ptr<HostSession> ended = session(device);
    {
        const std::lock_guard lock(sessionsMutex_);
        sessions_.erase(device);
    }
    if (ended) ended->retire();
    if (number != 0) forgotten_(number);
    std::erase_if(snapshot_.sessions,
                  [&](const SessionSnapshot& session) { return session.deviceId == id; });
    publish();
}

void HostEngine::setPresence(Presence presence) {
    // Vale já para quem está se apresentando em outra thread.
    common_->admission.setPresence(presence);
    post([this, presence] {
        if (std::exchange(presence_, presence) == presence) return;
        if (presence != Presence::Here) {
            closeWindow();
            refuseQuestions(true);
        }
        for (const auto& session : sessions()) session->setPresence(presence);
        publish();
    });
}

void HostEngine::setWatched(bool watched) {
    post([this, watched] {
        watched_ = watched;
        for (const auto& session : sessions()) session->setWatched(watched);
    });
}

// ---- Pareamento ----

void HostEngine::openPairing(const Endpoint& address) {
    post([this, address] {
        closeWindow();
        const Bytes token = window_.open();
        snapshot_.failures.erase(kLan);
        PairingView& pairing = snapshot_.pairing;
        pairing.open = true;
        pairing.expires = executor_.clock().now() + window_.remaining();
        pairing.uri = Invite{address, token, identity_.fingerprint()}.toUri();
        pairingTimer_ = executor_.postAfter(window_.remaining(), [this] {
            // Quem já está respondendo a um pedido pode terminar.
            hideWindow();
            publish();
        });
        publish();
    });
}

void HostEngine::closePairing() {
    post([this] {
        closeWindow();
        publish();
    });
}

// Fora da interface, a janela de pareamento não pode continuar valendo sem ser vista.
void HostEngine::closeWindow() {
    window_.close();
    hideWindow();
    refuseQuestions(false);
}

void HostEngine::hideWindow() {
    executor_.cancel(pairingTimer_);
    snapshot_.pairing.open = false;
    snapshot_.pairing.uri.clear();
}

void HostEngine::ask(Question question) {
    post([this, question = std::move(question)]() mutable {
        questions_.push_back(std::move(question));
        showQuestion();
    });
}

void HostEngine::dismiss(const GreeterPtr& asker) {
    post([this, asker] {
        const auto found = std::ranges::find(questions_, asker, &Question::asker);
        if (found == questions_.end()) return;
        if (found == questions_.begin()) hideQuestion();
        questions_.erase(found);
        showQuestion();
        publish();
    });
}

// Uma pergunta que sai da tela sem resposta deixaria o aparelho esperando por um minuto.
void HostEngine::refuseQuestions(bool wired) {
    const auto leaves = [wired](const Question& question) {
        return wired || question.asker->route == RouteKind::Lan;
    };
    if (questions_.empty()) return;
    if (leaves(questions_.front())) hideQuestion();
    std::erase_if(questions_, [&](const Question& question) {
        if (!leaves(question)) return false;
        if (question.answer) question.answer(false);
        return true;
    });
    showQuestion();
}

// Uma por vez, na ordem de chegada: outra poderia trocar o nome e o número bem na hora do clique.
void HostEngine::showQuestion() {
    executor_.cancel(questionTimer_);
    PairingView& pairing = snapshot_.pairing;
    if (questions_.empty() || pairing.asking) return;
    const Micros wait = nextQuestion_ - executor_.clock().now();
    if (wait > Micros{0}) {
        questionTimer_ = executor_.postAfter(wait, [this] { showQuestion(); });
        return;
    }
    const Question& question = questions_.front();
    pairing.asking = true;
    pairing.origin = question.asker->origin;
    pairing.name = question.name;
    pairing.code = question.code;
    publish();
}

void HostEngine::hideQuestion() {
    PairingView& pairing = snapshot_.pairing;
    pairing.asking = false;
    pairing.origin.clear();
    pairing.name.clear();
    pairing.code.clear();
    nextQuestion_ = executor_.clock().now() + kBetweenQuestions;
}

void HostEngine::answerPairing(bool accepted) {
    post([this, accepted] {
        if (!snapshot_.pairing.asking) return;
        // Só a primeira resposta vale. A pergunta sai da tela quando o aparelho também terminar.
        if (auto answer = std::exchange(questions_.front().answer, nullptr)) answer(accepted);
    });
}

// ---- Estado ----

void HostEngine::updateSettings(const std::function<void(HostSettings&)>& change) {
    common_->updateSettings(change);
}

HostSettings HostEngine::settings() const {
    return common_->settings();
}

std::vector<TrustedPeer> HostEngine::trustedDevices() const {
    return common_->trust.list();
}

void HostEngine::publish() {
    snapshot_.nearby.clear();
    for (const auto& [device, greeter] : nearby_) {
        snapshot_.nearby.push_back({toHex(device), greeter->name, greeter->called});
    }
    changed_(snapshot_);
}

} // namespace md
