#include "md/device/engine.hpp"

#include <algorithm>
#include <array>
#include <future>
#include <utility>

#include "md/core/log.hpp"
#include "md/transport/cable_transport.hpp"
#include "md/transport/webrtc_transport.hpp"

namespace md {
namespace {

constexpr Micros kConnectTimeout{5'000'000};
// Um PC desligado pode ser ligado enquanto o aplicativo está aberto.
constexpr Micros kVigilInterval{10'000'000};
// "Emergência" na escala do Android: o sistema está prestes a desligar. Ligar a câmera assim que ela
// passa esquentaria tudo de novo, e por isso ela espera também o nível "crítico" acabar.
constexpr std::int32_t kThermalEmergency = 5;
constexpr std::int32_t kThermalCritical = 4;
constexpr Micros kMetricsInterval{1'000'000};
// O PC guarda a tela por 5 s e a remove em até 10 s; insistir além disso não recupera nada. A última
// espera se repete enquanto um PC bloqueado ou adormecido não volta.
constexpr std::array<Micros, 5> kReconnectDelays{
    Micros{200'000}, Micros{600'000}, Micros{1'200'000}, Micros{2'500'000}, Micros{4'000'000}};

// A falta de sinal pode passar sozinha. Uma recusa do PC, não.
bool mayPass(Reason reason) {
    return reason == Reason::LinkLost || reason == Reason::Unreachable || reason == Reason::Timeout;
}

// Quadro 16:9 com a altura pedida.
Size cameraSize(std::int32_t height) {
    return {height * 16 / 9, height};
}

} // namespace

struct DeviceEngine::Attempt {
    explicit Attempt(bool alone) : returning(alone) {}

    const bool returning; // o motor tenta voltar sozinho, sem ninguém ter pedido agora
    std::mutex mutex;
    // Serve só para cancelar. O acessório USB tem um dono por vez: um canal guardado aqui depois do
    // fim impediria a conexão seguinte.
    std::weak_ptr<ByteChannel> channel;
    bool canceled = false;
    std::atomic<bool> done{false};
    std::thread thread;

    // Falso quando a tentativa foi cancelada antes de o canal abrir.
    bool adopt(const std::shared_ptr<ByteChannel>& opened) {
        const std::lock_guard lock(mutex);
        channel = opened;
        return !canceled;
    }
    void cancel() {
        const std::lock_guard lock(mutex);
        canceled = true;
        if (const auto opened = channel.lock()) opened->close();
    }
};

struct DeviceEngine::Outcome {
    std::unique_ptr<Transport> transport;
    Fingerprint host{};
    std::string name;
    std::optional<Endpoint> address; // vazio no cabo
    bool resume = false;
    Reason reason = Reason::None;
};

DeviceEngine::DeviceEngine(Config config, DevicePlatform& platform)
    : platform_(platform), identity_(std::move(config.identity)),
      trust_(config.trustedJson, std::move(config.saveTrusted)),
      displayName_(msg::sanitizeLabel(config.displayName)),
      microphone_(AudioPurpose::Voice, [this](Bytes&& packet, Micros captured) {
          session_.use([&](Session& session) {
              const auto epoch = session.features().openEpoch(Feature::Microphone);
              if (!epoch) return false;
              Message message;
              message.stream = StreamId::Microphone;
              message.generation = *epoch;
              message.captureUs = static_cast<std::uint64_t>(captured.count());
              message.payload = std::move(packet);
              return session.sendMedia(std::move(message));
          });
      }) {}

DeviceEngine::~DeviceEngine() {
    std::promise<void> finished;
    executor_.post([&] {
        nearbyHosts_.clear();
        cancelAttempt();
        endSession(Reason::UserRequest);
        updateVigils();
        finished.set_value();
    });
    finished.get_future().wait();
    executor_.stop();
    for (const auto& attempt : retired_) attempt->thread.join();
}

void DeviceEngine::post(std::function<void()> task) {
    executor_.post(std::move(task));
}

// ---- Conexão ----

void DeviceEngine::connect(const Endpoint& host, bool allowPairing) {
    post([this, host, allowPairing] {
        ContactRequest request;
        request.ownName = displayName_;
        request.allowPairing = allowPairing;
        beginLan(host, std::move(request));
    });
}

void DeviceEngine::connect(const Invite& invite) {
    post([this, invite] {
        ContactRequest request;
        request.ownName = displayName_;
        request.token = invite.token;
        request.expected = invite.fingerprint;
        beginLan(invite.host, std::move(request));
        if (session_.get() == nullptr) setPhase(DevicePhase::AwaitingHost);
    });
}

void DeviceEngine::connect(std::unique_ptr<ByteChannel> channel, bool allowPairing) {
    post([this, shared = std::shared_ptr<ByteChannel>(std::move(channel)), allowPairing]() mutable {
        ContactRequest request;
        request.ownName = displayName_;
        request.allowPairing = allowPairing;
        begin([shared = std::move(shared)]() mutable { return std::exchange(shared, nullptr); },
              std::nullopt, std::move(request));
    });
}

void DeviceEngine::beginLan(const Endpoint& host, ContactRequest request, bool returning) {
    begin(
        [host]() -> std::shared_ptr<ByteChannel> {
            return SocketChannel::connect(host, kConnectTimeout);
        },
        host, std::move(request), returning);
}

void DeviceEngine::begin(OpenChannel open, std::optional<Endpoint> address, ContactRequest request,
                         bool returning) {
    cancelAttempt();
    joinRetired();
    // Ao trocar de rota, a sessão atual só termina quando a nova estiver autenticada. Se ela
    // falhar, a pessoa continua com a que tinha.
    if (session_.get() == nullptr && !returning) {
        // Só quem volta já sabe com quem vai falar.
        snapshot_.hostName.clear();
        setPhase(DevicePhase::Connecting);
    }
    auto attempt = std::make_shared<Attempt>(returning);
    attempt_ = attempt;
    attempt->thread = std::thread([this, attempt, open = std::move(open),
                                   address = std::move(address), request = std::move(request)] {
        runAttempt(attempt, open, address, request);
        attempt->done = true;
    });
}

void DeviceEngine::cancelAttempt() {
    executor_.cancel(reconnectTimer_);
    awaitingPerson_ = false;
    pairingAnswer_ = nullptr;
    snapshot_.pairingCode.clear();
    if (!attempt_) return;
    attempt_->cancel();
    retired_.push_back(std::move(attempt_));
}

void DeviceEngine::joinRetired() {
    std::erase_if(retired_, [](const std::shared_ptr<Attempt>& attempt) {
        if (!attempt->done) return false;
        attempt->thread.join();
        return true;
    });
}

// ---- Aviso aos PCs ----

void DeviceEngine::standBy(std::vector<KnownHost> hosts) {
    post([this, hosts = std::move(hosts)]() mutable {
        if (hosts == nearbyHosts_) return;
        nearbyHosts_ = std::move(hosts);
        updateVigils();
    });
}

// Com uma sessão, ou fora da vista da pessoa, o aparelho não está à disposição de ninguém.
void DeviceEngine::updateVigils() {
    const bool available = snapshot_.phase == DevicePhase::Idle && foreground_;
    std::erase_if(vigils_, [&](const auto& entry) {
        const bool wanted =
            std::ranges::find(nearbyHosts_, entry.first, &KnownHost::id) != nearbyHosts_.end();
        if (available && wanted && trust_.contains(entry.first)) return false;
        executor_.cancel(entry.second.retry);
        if (entry.second.attempt) {
            entry.second.attempt->cancel();
            retired_.push_back(entry.second.attempt);
        }
        return true;
    });
    if (!available) return;
    joinRetired();
    for (const KnownHost& host : nearbyHosts_) {
        if (!vigils_.contains(host.id) && trust_.contains(host.id)) watch(host);
    }
}

void DeviceEngine::watch(const KnownHost& host) {
    auto attempt = std::make_shared<Attempt>(true);
    vigils_[host.id] = {attempt, 0};
    ContactRequest request;
    request.ownName = displayName_;
    request.expected = host.id;
    request.standby = true;
    attempt->thread = std::thread([this, attempt, host, request = std::move(request)] {
        bool called = false;
        const std::shared_ptr<ByteChannel> channel =
            SocketChannel::connect(host.address, kConnectTimeout);
        if (channel && attempt->adopt(channel)) {
            const Greeting greeting =
                contactHost(std::make_unique<SharedChannel>(channel), identity_, request, *this);
            called = greeting.link && awaitCall(*greeting.link);
            channel->close();
        }
        post([this, host, attempt, called] { vigilEnded(host, attempt, called); });
        attempt->done = true;
    });
}

void DeviceEngine::vigilEnded(const KnownHost& host, const std::shared_ptr<Attempt>& attempt,
                              bool called) {
    const auto found = vigils_.find(host.id);
    if (found == vigils_.end() || found->second.attempt != attempt) return;
    retired_.push_back(std::exchange(found->second.attempt, nullptr));
    if (called) {
        log::info("conexão", "chamado pelo computador");
        ContactRequest request;
        request.ownName = displayName_;
        request.expected = host.id;
        return beginLan(host.address, std::move(request));
    }
    // Se foi o PC que desfez o vínculo, ele já saiu da lista de confiança e não é mais procurado.
    found->second.retry = executor_.postAfter(kVigilInterval, [this, id = host.id] {
        vigils_.erase(id);
        updateVigils();
    });
}

// ---- Tentativas ----

// Roda em thread própria: conectar e parear pode levar um minuto, e o motor continua atendendo.
void DeviceEngine::runAttempt(const std::shared_ptr<Attempt>& attempt, const OpenChannel& open,
                              const std::optional<Endpoint>& address,
                              const ContactRequest& request) {
    auto outcome = std::make_shared<Outcome>();
    outcome->address = address;
    outcome->resume = request.resume;
    outcome->reason = Reason::LinkLost;
    std::shared_ptr<ByteChannel> channel = open();
    // O canal do cabo já vem aberto: só a rede pode não alcançar o PC.
    if (!channel) outcome->reason = Reason::Unreachable;
    if (channel && attempt->adopt(channel)) {
        Greeting greeting =
            contactHost(std::make_unique<SharedChannel>(channel), identity_, request, *this);
        outcome->reason = greeting.reason;
        outcome->host = greeting.peer;
        outcome->name = std::move(greeting.name);
        if (greeting.link && !address) {
            outcome->reason = enterCable(*greeting.link, Role::Device);
            if (outcome->reason == Reason::None) {
                auto [link, pending] = greeting.link->release();
                outcome->transport =
                    std::make_unique<CableTransport>(std::move(link), std::move(pending));
            }
        } else if (greeting.link) {
            const auto* socket = dynamic_cast<const SocketChannel*>(channel.get());
            outcome->transport = std::make_unique<WebRtcTransport>(
                std::move(greeting.link),
                LanRoute{Role::Device, socket != nullptr ? socket->localAddress() : std::string{},
                         address->address});
        }
    }
    // Quem vê o motivo da falha pode tentar de novo na hora, e o cabo já precisa estar livre.
    channel.reset();
    post([this, attempt, outcome] { finishAttempt(attempt, outcome); });
}

void DeviceEngine::finishAttempt(const std::shared_ptr<Attempt>& attempt,
                                 const std::shared_ptr<Outcome>& outcome) {
    if (attempt != attempt_) return; // cancelada enquanto terminava
    retired_.push_back(std::move(attempt_));
    attempt_ = nullptr;
    pairingAnswer_ = nullptr;
    snapshot_.pairingCode.clear();
    if (!outcome->transport) {
        log::info("conexão", "não concluída ({})", toString(outcome->reason));
        if (session_.get() != nullptr) {
            snapshot_.reason = outcome->reason;
            publish();
        } else if (attempt->returning && mayPass(outcome->reason)) {
            scheduleReconnect(outcome->reason);
        } else {
            setPhase(DevicePhase::Idle, outcome->reason);
        }
        return;
    }
    endSession(Reason::Replaced);
    if (!outcome->resume) established_ = false;
    lastHost_ = outcome->address;
    hostId_ = outcome->host;
    snapshot_.hostName = outcome->name;
    snapshot_.hostId = toHex(outcome->host);
    snapshot_.hostAddress = lastHost_ ? lastHost_->toString() : std::string{};
    snapshot_.route = lastHost_ ? RouteKind::Lan : RouteKind::Usb;
    // make_unique não enxerga a base privada SessionObserver.
    std::unique_ptr<Session> session(
        new Session(Role::Device, executor_, std::move(outcome->transport), *this));
    FeatureBoard& features = session->features();
    features.setAvailable(Feature::Microphone, capabilities_.microphone);
    features.setAvailable(Feature::Camera, capabilities_.frontCamera || capabilities_.backCamera);
    for (const Feature feature : kAllFeatures) {
        // O PC diz o que está marcado do lado dele. Até a 0.1.3 ele não dizia, e na volta de uma
        // queda o pedido precisa sair daqui.
        const bool mine = ownerOf(feature) == Role::Device;
        const bool wanted = mine ? trust_.choice(hostId_, feature).wanted.value_or(false)
                                 : outcome->resume && lastWanted_[index(feature)];
        features.mark(feature, wanted);
    }
    Session& started = *session;
    session_.set(std::move(session));
    // Quem volta mostra que está voltando até chegar: a tela de conexão só piscaria no caminho.
    if (!attempt->returning) setPhase(DevicePhase::Connecting);
    started.start(capabilities_);
    metricsTimer_ = executor_.postAfter(kMetricsInterval, [this] { refreshMetrics(); });
}

// Uma queda merece alguns segundos de insistência. Um PC bloqueado diz que volta, e o motivo dele vale
// até lá: enquanto dorme, ele nem responde.
//
// Com o celular no bolso, a tela não pode voltar sozinha. O Android corta a rede de quem sai da
// frente, e a retomada espera a pessoa: setForeground() continua daqui.
void DeviceEngine::scheduleReconnect(Reason reason) {
    if (awaitingUnlock()) reason = Reason::Locked;
    const std::size_t last = kReconnectDelays.size() - 1;
    if (!lastHost_ || (reconnects_ > last && reason != Reason::Locked)) {
        return setPhase(DevicePhase::Idle, reason);
    }
    setPhase(DevicePhase::Reconnecting, reason);
    awaitingPerson_ = !foreground_;
    if (awaitingPerson_) return;
    const Micros delay = kReconnectDelays[std::min(reconnects_++, last)];
    reconnectTimer_ = executor_.postAfter(delay, [this] {
        ContactRequest request;
        request.ownName = displayName_;
        request.expected = hostId_;
        // Se o PC já estava bloqueado quando a pessoa pediu, não há sessão a retomar.
        request.resume = established_;
        beginLan(*lastHost_, std::move(request), true);
    });
}

void DeviceEngine::disconnect() {
    post([this] {
        cancelAttempt();
        endSession(Reason::UserRequest);
        setPhase(DevicePhase::Idle, Reason::UserRequest);
    });
}

void DeviceEngine::forget(const Fingerprint& host) {
    post([this, host] {
        (void)trust_.remove(host);
        // Revogar encerra na hora a sessão com aquele PC, inclusive a que tenta voltar.
        const bool current =
            session_.get() != nullptr || snapshot_.phase == DevicePhase::Reconnecting;
        if (current && hostId_ == host) {
            cancelAttempt();
            endSession(Reason::Revoked);
            setPhase(DevicePhase::Idle, Reason::Revoked);
        }
        updateVigils();
    });
}

void DeviceEngine::endSession(Reason reason) {
    executor_.cancel(metricsTimer_);
    if (Session* session = session_.get()) {
        session->close(reason);
        for (const Feature feature : kAllFeatures) {
            lastWanted_[index(feature)] = session->features().status(feature).wanted;
        }
        session_.reset();
    }
    // Invalida o aviso de encerramento que a própria sessão acabou de agendar.
    ++sessionSerial_;
    snapshot_.features = {};
    snapshot_.approvals.clear();
    snapshot_.screen = {};
    snapshot_.quality = {};
    snapshot_.host = {};
    cameraQuality_.reset();
    cameraLink_ = {};
    platform_.screenStopped();
    applyAudio();
    applyCamera();
}

// ---- Pareamento ----

bool DeviceEngine::isTrusted(const Fingerprint& peer) {
    return trust_.contains(peer);
}

bool DeviceEngine::trust(const Fingerprint& peer, const std::string& name) {
    return trust_.add(peer, name);
}

void DeviceEngine::forgotten(const Fingerprint& peer) {
    (void)trust_.remove(peer);
}

void DeviceEngine::askPairing(const std::string& name, const std::string& code,
                              std::function<void(bool)> answer) {
    post([this, name, code, answer = std::move(answer)]() mutable {
        pairingAnswer_ = std::move(answer);
        snapshot_.hostName = name;
        snapshot_.pairingCode = code;
        setPhase(DevicePhase::ComparingCode);
    });
}

void DeviceEngine::dismissPairing() {
    post([this] {
        pairingAnswer_ = nullptr;
        snapshot_.pairingCode.clear();
    });
}

void DeviceEngine::answerPairing(bool accepted) {
    post([this, accepted] {
        if (!pairingAnswer_) return;
        std::exchange(pairingAnswer_, nullptr)(accepted);
        if (accepted) setPhase(DevicePhase::AwaitingHost);
    });
}

// ---- Funções ----

void DeviceEngine::setFeature(Feature feature, bool on) {
    post([this, feature, on] {
        Session* session = session_.get();
        if (session == nullptr) return;
        std::erase(snapshot_.approvals, feature);
        FeatureBoard& features = session->features();
        if (!on) {
            features.turnOff(feature);
        } else if (tooHotFor(feature)) {
            features.mark(feature, true); // liga quando esfriar
            features.deny(feature, Reason::Thermal);
        } else {
            features.turnOn(feature);
        }
        publish();
    });
}

void DeviceEngine::answerApproval(Feature feature, bool approved) {
    post([this, feature, approved] {
        // O pedido pode ter sido retirado bem na hora do toque: não há mais o que permitir.
        if (std::erase(snapshot_.approvals, feature) == 0) return;
        FeatureBoard& features = session_.get()->features();
        if (approved) {
            trust_.decide(hostId_, feature, [](Choice& choice) { choice.allowed = true; });
        }
        if (approved && tooHotFor(feature)) {
            features.mark(feature, true);
            features.deny(feature, Reason::Thermal);
        } else {
            features.resolveApproval(feature, approved);
        }
        publish();
    });
}

void DeviceEngine::askAgain(const Fingerprint& host) {
    post([this, host] {
        for (const Feature sensor : {Feature::Microphone, Feature::Camera}) {
            trust_.decide(host, sensor, [](Choice& choice) { choice = {}; });
            Session* session = session_.get();
            if (session != nullptr && hostId_ == host) session->features().turnOff(sensor);
        }
    });
}

void DeviceEngine::interrupted(Feature feature, Reason reason) {
    post([this, feature, reason] {
        std::erase(snapshot_.approvals, feature);
        if (reason == Reason::PermissionDenied) {
            // Sem a permissão do Android, a que a pessoa deu ao PC não serve. O próximo pedido volta a
            // perguntar, e é a resposta que leva à janela do Android.
            trust_.decide(hostId_, feature, [](Choice& choice) { choice.allowed = false; });
        }
        if (Session* session = session_.get()) {
            FeatureBoard& features = session->features();
            if (ownerOf(feature) == Role::Device) {
                features.deny(feature, reason);
            } else {
                features.turnOff(feature, reason);
            }
        }
        publish();
    });
}

void DeviceEngine::stopSharing() {
    post([this] {
        if (Session* session = session_.get()) {
            session->features().revokeSensitive(Reason::UserRequest);
        }
    });
}

void DeviceEngine::setCameraPreference(CameraPreference preference) {
    post([this, preference] {
        if (snapshot_.camera == preference) return;
        snapshot_.camera = preference;
        cameraQuality_.reset();
        applyCamera();
        publish();
    });
}

void DeviceEngine::setProfile(QualityProfile profile) {
    post([this, profile] {
        snapshot_.profile = profile;
        if (Session* session = session_.get()) session->send(msg::ProfileUpdate{profile});
        publish();
    });
}

// O som que sobrou é descartado já no desligamento: voltaria a tocar quando a função religasse.
void DeviceEngine::applyAudio() {
    const Session* session = session_.get();
    const bool active = session != nullptr && session->state() == SessionState::Active;
    const bool playback =
        active && snapshot_.features[index(Feature::Playback)].state == FeatureState::On;
    const bool microphone =
        active && snapshot_.features[index(Feature::Microphone)].state == FeatureState::On;
    if (!playback) playback_.flush();
    microphone_.setOpen(microphone);
    if (playback == playbackOpen_ && microphone == microphoneOpen_) return;
    playbackOpen_ = playback;
    microphoneOpen_ = microphone;
    platform_.audioPlanned(playback, microphone);
}

// Refaz o plano inteiro e só o repassa quando muda: reabrir o sensor à toa interrompe a imagem.
void DeviceEngine::applyCamera() {
    Session* session = session_.get();
    const FeatureStatus status = snapshot_.features[index(Feature::Camera)];
    std::optional<CameraPlan> plan;
    if (session != nullptr && status.state == FeatureState::On) {
        const std::int32_t limit = capabilities_.encoder.maxSize.valid()
                                       ? std::min(capabilities_.encoder.maxSize.width,
                                                  capabilities_.encoder.maxSize.height)
                                       : 720;
        const std::int32_t height = std::min(snapshot_.camera.maxHeight, limit);
        if (!cameraQuality_) {
            cameraQuality_.emplace(cameraSize(height),
                                   referenceBitrate(cameraSize(height), 30, snapshot_.route),
                                   cameraLevels(height));
            cameraQuality_->setThermal(executor_.clock().now(), thermal_);
        }
        const VideoTarget& target = cameraQuality_->target();
        plan = CameraPlan{status.epoch, target.video, target.fps, target.bitrate,
                          snapshot_.camera.front};
    } else {
        cameraQuality_.reset();
    }
    if (plan == cameraPlan_) return;
    const bool described = plan && cameraPlan_ && plan->epoch == cameraPlan_->epoch &&
                           plan->video == cameraPlan_->video && plan->front == cameraPlan_->front;
    cameraPlan_ = plan;
    if (plan) {
        session->transport().setTargetBitrate(StreamId::Camera, plan->bitrate);
        if (!described) describeCamera();
    }
    platform_.cameraPlanned(plan);
}

void DeviceEngine::describeCamera() {
    Session* session = session_.get();
    if (session == nullptr || !cameraPlan_) return;
    msg::CameraConfig config;
    config.epoch = cameraPlan_->epoch;
    config.video = cameraPlan_->video;
    config.fps = cameraPlan_->fps;
    config.rotationDegrees = cameraRotation_;
    config.front = cameraPlan_->front;
    config.maxHeight = snapshot_.camera.maxHeight;
    session->send(config);
}

void DeviceEngine::setCameraRotation(std::int32_t degrees) {
    post([this, degrees] {
        if (cameraRotation_ == degrees) return;
        cameraRotation_ = degrees;
        describeCamera();
    });
}

void DeviceEngine::applyScreen(const msg::ScreenConfig& config) {
    Session* session = session_.get();
    // Todo toque em curso pertence à geometria anterior.
    cancelContacts();
    snapshot_.screen = config;
    session->setScreenGeneration(config.generation);
    updateViewport();
    platform_.screenConfigured(config);
    session->send(msg::ScreenConfigAck{config.layout});
    publish();
}

void DeviceEngine::updateViewport() {
    if (!snapshot_.screen.display.valid() || !view_.valid()) return;
    touch_.setLayout(snapshot_.screen.layout, Viewport(snapshot_.screen.display, view_));
}

// ---- Situação do aparelho ----

void DeviceEngine::setCapabilities(const msg::DeviceCapabilities& capabilities) {
    post([this, capabilities] {
        capabilities_ = capabilities;
        if (Session* session = session_.get()) {
            FeatureBoard& features = session->features();
            features.setAvailable(Feature::Microphone, capabilities.microphone);
            features.setAvailable(Feature::Camera,
                                  capabilities.frontCamera || capabilities.backCamera);
        }
    });
}

void DeviceEngine::setDisplayName(const std::string& name) {
    post([this, name = msg::sanitizeLabel(name)] { displayName_ = name; });
}

void DeviceEngine::setForeground(bool foreground) {
    post([this, foreground] {
        if (foreground_ == foreground) return;
        foreground_ = foreground;
        updateVigils();
        if (foreground && awaitingPerson_) {
            reconnects_ = 0;
            return scheduleReconnect(snapshot_.reason);
        }
        Session* session = session_.get();
        if (session == nullptr) return;
        if (foreground) return restore();
        for (const Feature feature : kAllFeatures) {
            session->features().turnOff(feature, Reason::Background);
        }
        snapshot_.approvals.clear();
        publish();
    });
}

// Câmera e microfone só voltam com o aplicativo à vista, onde o aviso de que estão ligados aparece.
void DeviceEngine::restore() {
    Session* session = session_.get();
    if (!foreground_ || session == nullptr || session->state() != SessionState::Active) return;
    FeatureBoard& features = session->features();
    for (const Feature feature : kAllFeatures) {
        const FeatureStatus& status = features.status(feature);
        // O que o bloqueio do PC pausou, ele mesmo religa.
        if (status.wanted && status.state == FeatureState::Off && !tooHotFor(feature) &&
            status.reason != Reason::Locked) {
            features.turnOn(feature);
        }
    }
}

void DeviceEngine::setPanel(Size panel, std::int32_t densityDpi) {
    post([this, panel, densityDpi] {
        if (capabilities_.panel == panel && capabilities_.densityDpi == densityDpi) return;
        capabilities_.panel = panel;
        capabilities_.densityDpi = densityDpi;
        if (Session* session = session_.get()) session->send(msg::PanelChanged{panel, densityDpi});
    });
}

void DeviceEngine::setThermal(std::int32_t status) {
    post([this, status] {
        if (thermal_ == status) return;
        thermal_ = status;
        const bool cooled = overheated_ && status < kThermalCritical;
        overheated_ = !cooled && (overheated_ || status >= kThermalEmergency);
        if (Session* session = session_.get()) {
            session->send(msg::ThermalUpdate{status});
            // As demais funções seguem, com a imagem reduzida pelo PC.
            if (overheated_) session->features().turnOff(Feature::Camera, Reason::Thermal);
        }
        if (cooled) restore();
        if (cameraQuality_ && cameraQuality_->setThermal(executor_.clock().now(), status)) {
            applyCamera();
        }
    });
}

void DeviceEngine::setView(Size view) {
    post([this, view] {
        if (view_ == view) return;
        cancelContacts();
        view_ = view;
        updateViewport();
    });
}

// ---- Mídia ----

void DeviceEngine::touch(std::vector<TouchSample> samples) {
    post([this, samples = std::move(samples)] {
        Session* session = session_.get();
        if (session == nullptr || !session->features().isOn(Feature::Touch)) return;
        const auto now = static_cast<std::uint64_t>(executor_.clock().now().count());
        if (const auto frame = touch_.encode(samples, now)) session->sendTouch(*frame);
    });
}

void DeviceEngine::cancelTouch() {
    post([this] { cancelContacts(); });
}

void DeviceEngine::cancelContacts() {
    const auto now = static_cast<std::uint64_t>(executor_.clock().now().count());
    const auto frame = touch_.cancelAll(now);
    Session* session = session_.get();
    if (frame && session != nullptr) session->sendTouch(*frame);
}

bool DeviceEngine::sendCameraFrame(std::uint32_t epoch, Bytes&& annexB, Micros captured,
                                   bool keyframe) {
    return session_.use([&](Session& session) {
        Message message;
        message.stream = StreamId::Camera;
        message.generation = epoch;
        message.captureUs = static_cast<std::uint64_t>(captured.count());
        message.keyframe = keyframe;
        message.payload = std::move(annexB);
        return session.sendMedia(std::move(message));
    });
}

void DeviceEngine::framePresented(std::uint64_t captureUs, Micros presented) {
    session_.use([&](Session& session) {
        session.notePresented(StreamId::Screen, captureUs, presented);
        return true;
    });
}

void DeviceEngine::requestScreenKeyframe() {
    session_.use(
        [](Session& session) { return session.send(msg::KeyframeRequest{StreamId::Screen}); });
}

// ---- Eventos da sessão ----

void DeviceEngine::onSessionMessage(const msg::SessionMessage& message) {
    if (const auto* host = std::get_if<msg::HostCapabilities>(&message)) {
        snapshot_.host = *host;
        reconnects_ = 0;
        established_ = true;
        // setThermal() só avisa mudanças: um aparelho que já chega quente precisa contar.
        if (thermal_ != 0) session_.get()->send(msg::ThermalUpdate{thermal_});
        // O mesmo vale para a tela medida ou girada enquanto a conexão se abria.
        if (capabilities_.panel.valid()) {
            session_.get()->send(msg::PanelChanged{capabilities_.panel, capabilities_.densityDpi});
        }
        setPhase(DevicePhase::Connected);
        restore();
    } else if (const auto* screen = std::get_if<msg::ScreenConfig>(&message)) {
        applyScreen(*screen);
    } else if (const auto* quality = std::get_if<msg::QualityNotice>(&message)) {
        if (quality->stream == StreamId::Screen) snapshot_.quality = *quality;
        publish();
    } else if (const auto* profile = std::get_if<msg::ProfileUpdate>(&message)) {
        snapshot_.profile = profile->profile;
        publish();
    } else if (const auto* request = std::get_if<msg::KeyframeRequest>(&message)) {
        if (request->stream == StreamId::Camera) platform_.cameraKeyframeNeeded();
    } else if (const auto* control = std::get_if<msg::CameraControl>(&message)) {
        snapshot_.camera = {control->front, control->maxHeight};
        cameraQuality_.reset();
        applyCamera();
        publish();
    } else if (const auto* report = std::get_if<msg::ReceiverReport>(&message)) {
        if (report->stream != StreamId::Camera) return;
        const StreamMetrics& sent = session_.get()->metrics().of(StreamId::Camera);
        Transport& transport = session_.get()->transport();
        const std::optional<LinkSample> sample =
            cameraLink_.add(*report, sent.bytes, transport.takeSendStats(StreamId::Camera));
        if (!sample || !cameraQuality_) return;
        const bool changed = cameraQuality_->update(executor_.clock().now(), *sample);
        transport.setLinkLimit(StreamId::Camera, cameraQuality_->limit());
        if (changed) applyCamera();
    }
}

void DeviceEngine::onFeatureChanged(Feature feature, FeatureStatus status) {
    const FeatureStatus before = std::exchange(snapshot_.features[index(feature)], status);
    // Antes de haver sessão, a marca é a que acabou de ser lida.
    if (session_.get() != nullptr && ownerOf(feature) == Role::Device &&
        status.wanted != before.wanted) {
        trust_.decide(hostId_, feature, [&](Choice& choice) { choice.wanted = status.wanted; });
    }
    // Uma sessão nova acabou de oferecer a função.
    if (before.state == FeatureState::Unavailable && status.state != FeatureState::Unavailable) {
        post([this] { restore(); });
    }
    if (status.state != FeatureState::Requested) std::erase(snapshot_.approvals, feature);
    if (status.state == FeatureState::On && !foreground_) {
        // O PC ligou algo, ou a conexão terminou de abrir, com o aplicativo fora da vista.
        post([this, feature] {
            Session* session = session_.get();
            if (session == nullptr || foreground_) return;
            session->features().turnOff(feature, Reason::Background);
        });
    }
    switch (feature) {
    case Feature::Screen:
        if (status.state != FeatureState::On) platform_.screenStopped();
        break;
    case Feature::Touch:
        if (status.state != FeatureState::On) cancelContacts();
        break;
    case Feature::Playback:
    case Feature::Microphone: applyAudio(); break;
    case Feature::Camera: applyCamera(); break;
    }
    publish();
}

void DeviceEngine::onApprovalNeeded(Feature feature) {
    FeatureBoard& features = session_.get()->features();
    // Permitida uma vez, a função fica marcada, mesmo que só possa ligar depois.
    const bool allowed = features.status(feature).wanted || trust_.choice(hostId_, feature).allowed;
    if (allowed) features.mark(feature, true);
    if (!foreground_) return features.deny(feature, Reason::Background);
    if (tooHotFor(feature)) return features.deny(feature, Reason::Thermal);
    if (allowed) return features.resolveApproval(feature, true);
    snapshot_.approvals.push_back(feature);
    publish();
}

void DeviceEngine::onSuspended() {
    platform_.screenStopped();
    applyAudio();
    setPhase(DevicePhase::Suspended, Reason::LinkLost);
}

void DeviceEngine::onResumed() {
    applyAudio();
    if (snapshot_.features[index(Feature::Screen)].state == FeatureState::On &&
        snapshot_.screen.display.valid()) {
        platform_.screenConfigured(snapshot_.screen);
        requestScreenKeyframe();
    }
    setPhase(DevicePhase::Connected);
    restore();
}

void DeviceEngine::onSessionClosed(Reason reason) {
    // A sessão ainda está na pilha de chamadas; o desmonte fica para a próxima tarefa.
    post([this, reason, serial = sessionSerial_] {
        if (serial != sessionSerial_) return;
        endSession(reason);
        // O vínculo desfeito no PC também não vale mais aqui.
        if (reason == Reason::Revoked) (void)trust_.remove(hostId_);
        if (attempt_) {
            setPhase(DevicePhase::Connecting); // a nova rota já está a caminho
        } else if (reason == Reason::Locked ||
                   ((established_ || awaitingUnlock()) && mayPass(reason))) {
            scheduleReconnect(reason);
        } else {
            setPhase(DevicePhase::Idle, reason);
        }
    });
}

void DeviceEngine::onMedia(Message&& message) {
    if (message.stream == StreamId::Screen) {
        platform_.screenFrame(std::move(message));
    } else if (message.stream == StreamId::Playback) {
        playback_.push(message, SteadyClock::instance().now());
    }
}

void DeviceEngine::onKeyframeNeeded(StreamId stream) {
    if (stream == StreamId::Camera) platform_.cameraKeyframeNeeded();
}

// ---- Estado ----

void DeviceEngine::setPhase(DevicePhase phase, Reason reason) {
    snapshot_.phase = phase;
    snapshot_.reason = reason;
    publish();
    updateVigils();
}

void DeviceEngine::publish() {
    platform_.snapshotChanged(snapshot_);
}

void DeviceEngine::refreshMetrics() {
    Session* session = session_.get();
    if (session == nullptr) return;
    metricsTimer_ = executor_.postAfter(kMetricsInterval, [this] { refreshMetrics(); });
    snapshot_.latencyMs = session->metrics().of(StreamId::Screen).latencyMs.percentiles().p50;
    snapshot_.rttMs = session->metrics().rttMs.percentiles().p50;
    publish();
}

} // namespace md
