// O estado só muda na thread da sessão. O que vem de outras threads chega por post().
#include "md/host/session.hpp"

#include <algorithm>
#include <cmath>
#include <future>
#include <utility>

#include "common.hpp"
#include "md/core/log.hpp"

namespace md {
namespace {

// Prazos da seção 9 do PRD: a saída fica reservada por até 5 s a partir da perda.
constexpr Micros kRetention{5'000'000};
constexpr Micros kMetricsInterval{1'000'000};
// A queda do serviço de mídia só é conferida a cada kMetricsInterval. Antes disso, o ambiente ou a
// captura podem já ter encerrado a tela por causa dela.
constexpr Micros kScreenLoss = 2 * kMetricsInterval;
// Ritmo do medidor de voz enquanto nenhum programa grava.
constexpr Micros kMeterInterval{20'000};
constexpr std::size_t kMeterFrames = 960;
// Durante a rotação o aparelho informa tamanhos intermediários.
constexpr Micros kPanelSettle{300'000};
constexpr Micros kKeyframeInterval{250'000};
// Duas falhas da câmera neste prazo dizem que abrir de novo não adianta.
constexpr Micros kCameraRetry{10'000'000};
// Imagem parada na fila de saída por mais do que isto: pular é melhor do que atrasar.
constexpr Micros kMaxBacklog{33'000};
constexpr Size kDefaultPanel{1920, 1080};
constexpr Size kDefaultDecoder{1920, 1088};

// Escala inicial para que textos tenham um tamanho confortável no painel do aparelho.
double suggestedScale(Size display, const msg::DeviceCapabilities& device) {
    if (!device.panel.valid() || device.densityDpi <= 0) return 1.0;
    const double shortDisplay = std::min(display.width, display.height);
    const double shortPanel = std::min(device.panel.width, device.panel.height);
    const double density = device.densityDpi * shortDisplay / shortPanel;
    // Abaixo de 720 pontos de altura muitas janelas do sistema não cabem.
    const double scale = std::min(density / 160.0, shortDisplay / 720.0);
    return std::clamp(std::round(scale * 4.0) / 4.0, 1.0, 3.0);
}

bool keepsScreen(Reason reason) {
    return reason == Reason::LinkLost || reason == Reason::Timeout || reason == Reason::Replaced;
}

} // namespace

HostSession::HostSession(HostCommon& common, std::shared_ptr<HostPlatform> platform,
                         const Fingerprint& device, std::int32_t number)
    : common_(common), platform_(std::move(platform)), device_(device),
      playback_(AudioPurpose::Playback, [this](Bytes&& packet, Micros captured) {
          session_.use([&](Session& session) {
              const auto epoch = session.features().openEpoch(Feature::Playback);
              if (!epoch) return false;
              Message message;
              message.stream = StreamId::Playback;
              message.generation = *epoch;
              message.captureUs = static_cast<std::uint64_t>(captured.count());
              message.payload = std::move(packet);
              return session.sendMedia(std::move(message));
          });
      }) {
    snapshot_.deviceId = toHex(device);
    snapshot_.number = number;
}

HostSession::~HostSession() {
    retire();
}

void HostSession::retire() {
    if (retired_.exchange(true)) return;
    std::promise<void> finished;
    end(Reason::UserRequest, [&] { finished.set_value(); });
    finished.get_future().wait();
    executor_.stop();
}

// ---- Conexão ----

void HostSession::adopt(std::shared_ptr<Arrival> arrival) {
    post([this, arrival = std::move(arrival)] { begin(*arrival); });
}

void HostSession::begin(Arrival& arrival) {
    // O mesmo aparelho voltou, ou trocou de rota: tela e dispositivos continuam os mesmos.
    endSession(Reason::Replaced);
    executor_.cancel(retentionTimer_);
    lostAt_.reset();
    common_.admission.settle(device_);

    // O que ficou reservado durante a queda pode ter morrido com o serviço de mídia.
    if (!platform_->intact()) dropResources();
    snapshot_.abilities = platform_->abilities();
    openDevices();
    executor_.cancel(screenTimer_);
    snapshot_.route = arrival.route;
    snapshot_.origin = arrival.origin;
    snapshot_.deviceName = arrival.name;
    snapshot_.camera = {};
    snapshot_.metrics = {};
    // O que se aprendeu da rede e do aparelho na conexão anterior não vale para esta.
    quality_.reset();
    screenLink_ = {};
    thermal_ = 0;
    const HostSettings current = common_.settings();
    const auto known = current.devices.find(snapshot_.deviceId);
    snapshot_.preferences = known != current.devices.end() ? known->second : DevicePreferences{};

    // make_unique não enxerga a base privada SessionObserver.
    std::unique_ptr<Session> session(
        new Session(Role::Host, executor_, std::move(arrival.transport), *this));
    msg::HostCapabilities capabilities;
    for (const Feature feature : kAllFeatures) {
        const bool available = snapshot_.abilities.available[index(feature)];
        session->features().setAvailable(feature, available);
        if (available) capabilities.features.push_back(feature);
        if (ownerOf(feature) != Role::Host) continue;
        // Enquanto ninguém escolheu nada para este aparelho, vale a preferência geral.
        const bool usual = feature == Feature::Screen && current.startScreen;
        const Choice choice = common_.trust.choice(device_, feature);
        session->features().mark(feature, choice.wanted.value_or(usual));
    }
    capabilities.speakersName = snapshot_.abilities.speakers.label;
    capabilities.microphoneName = snapshot_.abilities.microphone.label;
    capabilities.cameraName = snapshot_.abilities.camera.label;

    ++sessionSerial_;
    Session& started = *session;
    session_.set(std::move(session));
    setPhase(HostPhase::Connecting);
    started.start(capabilities);
    metricsTimer_ = executor_.postAfter(kMetricsInterval, [this] { refreshMetrics(); });
}

void HostSession::end(Reason reason, std::function<void()> done) {
    post([this, reason, done = std::move(done)] {
        conclude(reason);
        if (done) done();
    });
}

void HostSession::setPresence(Presence presence) {
    post([this, presence] {
        if (std::exchange(presence_, presence) == presence) return;
        if (presence == Presence::Here) return restore();
        // O GNOME fecha a tela pouco antes de avisar do bloqueio, e isso não foi escolha de ninguém.
        executor_.cancel(screenTimer_);
        if (presence == Presence::Away && snapshot_.phase != HostPhase::Idle) {
            conclude(Reason::Locked);
        } else if (Session* session = session_.get()) {
            FeatureBoard& features = session->features();
            features.revokeSensitive(Reason::Locked);
            const FeatureStatus screen = features.status(Feature::Screen);
            // Uma falha também se tenta de novo na volta, porque pode ter sido o mesmo fechamento.
            const bool lost = screen.reason == Reason::Revoked || screen.reason == Reason::Internal;
            if (screen.wanted && lost) features.deny(Feature::Screen, Reason::Locked);
        }
        publish();
    });
}

void HostSession::settingsChanged() {
    post([this] { refitScreen(); });
}

void HostSession::endSession(Reason reason) {
    if (Session* session = session_.get()) session->close(reason);
    // Invalida o aviso de encerramento que a própria sessão acabou de agendar.
    ++sessionSerial_;
    stopStream();
    executor_.cancel(metricsTimer_);
    executor_.cancel(meterTimer_);
    session_.reset();
    snapshot_.features = {};
    snapshot_.approvals.clear();
}

void HostSession::finishSession(Reason reason) {
    const bool lost = keepsScreen(reason);
    // O Android corta a rede de quem sai da frente: culpar o cabo ou a rede enganaria a pessoa.
    const auto away = [this](Feature feature) {
        return snapshot_.features[index(feature)].reason == Reason::Background;
    };
    const Reason cause =
        lost && (away(Feature::Screen) || away(Feature::Playback)) ? Reason::Background : reason;
    endSession(reason);
    const Micros now = executor_.clock().now();
    const Micros left = lostAt_.value_or(now) + kRetention - now;
    if (!lost || left <= Micros{0}) {
        release(lost);
        // O vínculo desfeito no aparelho também não vale mais aqui.
        if (reason == Reason::Revoked) {
            (void)common_.trust.remove(device_);
            common_.sessionRevoked(device_);
        }
        setPhase(HostPhase::Idle, cause);
        return;
    }
    retentionTimer_ = executor_.postAfter(left, [this, cause] {
        release(true);
        setPhase(HostPhase::Idle, cause);
    });
    setPhase(HostPhase::Waiting, cause);
}

// Termina sem guardar a tela.
void HostSession::conclude(Reason reason) {
    endSession(reason);
    // Só volta sozinho quem perdeu a sessão sem que ninguém pedisse.
    release(reason == Reason::Locked || reason == Reason::LinkLost);
    setPhase(HostPhase::Idle, reason);
}

void HostSession::release(bool mayReturn) {
    executor_.cancel(retentionTimer_);
    executor_.cancel(panelTimer_);
    lostAt_.reset();
    dropResources();
    common_.admission.release(device_, mayReturn);
}

void HostSession::dropResources() {
    closeScreen(Reason::UserRequest);
    speakers_.reset();
    microphoneDevice_.reset();
    camera_.reset();
}

// O serviço de mídia do sistema reiniciou e levou a tela e os dispositivos. Uma sessão nova refaz
// tudo, e o aparelho, para quem isto é uma queda, volta a se conectar sozinho.
void HostSession::startOver() {
    log::warn("host", "o serviço de mídia do sistema reiniciou; a sessão vai recomeçar");
    // Se a tela acabou de se encerrar, foi por isto, e não por escolha de alguém.
    executor_.cancel(screenTimer_);
    conclude(Reason::LinkLost);
}

// ---- Funções ----

void HostSession::setFeature(Feature feature, bool on) {
    post([this, feature, on] {
        Session* session = session_.get();
        if (session == nullptr) return;
        std::erase(snapshot_.approvals, feature);
        if (feature == Feature::Screen) {
            on ? openScreen() : closeScreen(Reason::UserRequest);
        } else if (feature == Feature::Touch && on) {
            enableTouch();
        } else if (on) {
            session->features().turnOn(feature);
        } else {
            session->features().turnOff(feature);
        }
        publish();
    });
}

void HostSession::answerApproval(Feature feature, bool approved) {
    post([this, feature, approved] {
        std::erase(snapshot_.approvals, feature);
        Session* session = session_.get();
        if (session == nullptr) return;
        if (approved && feature == Feature::Touch) {
            common_.trust.decide(device_, feature, [](Choice& choice) { choice.allowed = true; });
            enableTouch();
        } else {
            session->features().resolveApproval(feature, approved);
        }
        publish();
    });
}

void HostSession::restore() {
    Session* session = session_.get();
    if (session == nullptr || session->state() != SessionState::Active) return;
    FeatureBoard& features = session->features();
    // Uma falha espera a pessoa ou a próxima conexão. O que o aplicativo do aparelho interrompeu ao
    // sair da frente, ele mesmo pede ao voltar.
    const auto waiting = [&](Feature feature) {
        const FeatureStatus& status = features.status(feature);
        return status.wanted && status.state == FeatureState::Off &&
               (status.reason == Reason::None || status.reason == Reason::LinkLost ||
                status.reason == Reason::Locked);
    };
    if (waiting(Feature::Screen)) openScreen();
    if (waiting(Feature::Playback)) features.turnOn(Feature::Playback);
    if (!attended()) return;
    if (features.isOn(Feature::Screen) && waiting(Feature::Touch)) restoreTouch();
    for (const Feature sensor : {Feature::Microphone, Feature::Camera}) {
        if (waiting(sensor)) features.turnOn(sensor);
    }
}

void HostSession::setWatched(bool watched) {
    post([this, watched] {
        if (std::exchange(watched_, watched) == watched) return;
        if (watched) return restore();
        if (Session* session = session_.get()) session->features().revokeSensitive(pause());
    });
}

void HostSession::stopSharing() {
    post([this] {
        if (Session* session = session_.get()) {
            session->features().revokeSensitive(Reason::UserRequest);
        }
    });
}

void HostSession::pullVoice(std::span<float> out) {
    // Um bloco disputado com o medidor vira silêncio: a thread de áudio nunca espera.
    if (pullingVoice_.exchange(true, std::memory_order_acquire)) {
        std::ranges::fill(out, 0.0F);
        return;
    }
    float peak = 0.0F;
    if (microphoneOpen_ && microphone_.pull(out, SteadyClock::instance().now())) {
        for (const float sample : out) peak = std::max(peak, std::abs(sample));
    } else {
        std::ranges::fill(out, 0.0F);
    }
    // Sobe na hora e desce aos poucos, como um medidor comum.
    microphonePeak_ = std::max(peak, microphonePeak_ * 0.9F);
    pullingVoice_.store(false, std::memory_order_release);
}

void HostSession::meterVoice() {
    meterTimer_ = executor_.postAfter(kMeterInterval, [this] { meterVoice(); });
    const Micros now = executor_.clock().now();
    if (!microphoneOpen_ || now - Micros{lastPull_} < kMeterInterval * 4) return;
    std::array<float, kMeterFrames> discarded{};
    pullVoice(discarded);
}

// Marca o toque e o liga assim que der.
void HostSession::enableTouch() {
    if (!snapshot_.abilities.available[index(Feature::Touch)]) return;
    FeatureBoard& features = session_.get()->features();
    features.mark(Feature::Touch, true);
    if (snapshot_.screenPhase == ScreenPhase::Asking) return; // presentScreen() continua daqui
    if (!attended() || !features.isOn(Feature::Screen)) {
        // Sem tela não há onde tocar, e sem alguém aqui ninguém veria que ele está ligado.
        features.deny(Feature::Touch, pause());
    } else if (touch_) {
        features.turnOn(Feature::Touch);
    } else {
        // A tela foi aberta sem toque e o ambiente só o concede em uma autorização nova.
        closeScreen(Reason::Replaced);
        openScreen();
    }
}

// O toque marcado vem com a tela, a menos que a pessoa o tenha recusado na janela do sistema.
void HostSession::restoreTouch() {
    FeatureBoard& features = session_.get()->features();
    const FeatureStatus& touch = features.status(Feature::Touch);
    if (!touch.wanted || touch.state != FeatureState::Off) return;
    if (!touch_ && std::exchange(askedTouch_, false)) {
        features.deny(Feature::Touch, Reason::PermissionDenied);
    } else {
        enableTouch();
    }
}

// Reaproveita os que já existem: recriá-los derrubaria a chamada ou a gravação de outro programa.
void HostSession::openDevices() {
    if (!speakers_ && snapshot_.abilities.available[index(Feature::Playback)]) {
        speakers_ = platform_->openSpeakers(
            [this](std::span<const float> samples) { playback_.push(samples); });
    }
    if (!microphoneDevice_ && snapshot_.abilities.available[index(Feature::Microphone)]) {
        microphoneDevice_ = platform_->openMicrophone([this](std::span<float> out) {
            lastPull_ = SteadyClock::instance().now().count();
            pullVoice(out);
        });
    }
    if (!camera_ && snapshot_.abilities.available[index(Feature::Camera)]) {
        CameraOutput::Events events;
        events.keyframeNeeded = [this] {
            session_.use([](Session& session) {
                return session.send(msg::KeyframeRequest{StreamId::Camera});
            });
        };
        events.failed = [this] { post([this] { cameraFailed(); }); };
        camera_ = platform_->openCamera(std::move(events));
    }
}

void HostSession::listen(bool on) {
    playback_.setOpen(on);
    if (speakers_) speakers_->setActive(on);
}

void HostSession::hear(bool on) {
    microphoneOpen_ = on;
    if (!on) microphone_.flush();
    if (microphoneDevice_) microphoneDevice_->setActive(on);
    executor_.cancel(meterTimer_);
    if (on) meterVoice();
}

// A primeira falha pode ser de um quadro estragado, e abrir de novo resolve. Se ela volta logo, a
// câmera se desliga e diz por quê, em vez de parecer ligada com a imagem parada.
void HostSession::cameraFailed() {
    Session* session = session_.get();
    if (!camera_ || session == nullptr || !session->features().isOn(Feature::Camera)) return;
    const Micros now = executor_.clock().now();
    const bool again = cameraFailedAt_ && now - *cameraFailedAt_ < kCameraRetry;
    cameraFailedAt_ = now;
    if (again) return session->features().turnOff(Feature::Camera, Reason::Internal);
    camera_->setOpen(true);
    session->send(msg::KeyframeRequest{StreamId::Camera});
}

void HostSession::setProfile(QualityProfile profile) {
    post([this, profile] {
        snapshot_.preferences.profile = profile;
        savePreferences();
        if (Session* session = session_.get()) session->send(msg::ProfileUpdate{profile});
        if (quality_) {
            const Size display = snapshot_.screen.display;
            std::vector<VideoLevel> levels = screenLevels(profile, snapshot_.device.refreshHz);
            const std::uint32_t reference =
                referenceBitrate(display, levels.front().fps, snapshot_.route);
            quality_->reconfigure(display, reference, std::move(levels));
            applyQuality();
        }
        publish();
    });
}

void HostSession::setOrientation(Orientation orientation) {
    post([this, orientation] {
        snapshot_.preferences.orientation = orientation;
        savePreferences();
        refitScreen();
        publish();
    });
}

void HostSession::setCamera(bool front, std::int32_t maxHeight) {
    post([this, front, maxHeight] {
        snapshot_.cameraMaxHeight = maxHeight;
        if (Session* session = session_.get()) session->send(msg::CameraControl{front, maxHeight});
        publish();
    });
}

void HostSession::arrange(Placement placement) {
    placement.scale = std::clamp(placement.scale, 1.0, 3.0);
    auto handled = std::make_shared<std::promise<void>>();
    const auto done = handled->get_future();
    post([this, placement = std::move(placement), handled = std::move(handled)] {
        snapshot_.preferences.placement = placement;
        snapshot_.misplaced = false;
        savePreferences();
        if (streaming_) {
            screen_->arrange(placement);
        } else {
            arranged_ = false; // com o aparelho ausente, o lugar escolhido espera a imagem voltar
        }
        publish();
        handled->set_value();
    });
    done.wait(); // desligada do motor, a sessão descarta a tarefa, e a espera também termina
}

// ---- Tela ----

Size HostSession::displayFor(const msg::DeviceCapabilities& device) const {
    Size panel = device.panel.valid() ? device.panel : kDefaultPanel;
    const Orientation wanted = snapshot_.preferences.orientation;
    const bool fixed = wanted != Orientation::Automatic;
    if (fixed && panel.portrait() != (wanted == Orientation::Portrait)) panel = panel.transposed();
    const Size decoder = device.decoder.maxSize.valid() ? device.decoder.maxSize : kDefaultDecoder;
    return chooseDisplaySize(panel, decoder, common_.settings().maxShortSide);
}

Placement HostSession::placementFor(Size display) const {
    return snapshot_.preferences.placement.value_or(
        Placement{suggestedScale(display, snapshot_.device), std::nullopt});
}

// Cada abertura tem um número. Um aviso atrasado da tela anterior não pode mexer na atual.
void HostSession::openScreen() {
    FeatureBoard& features = session_.get()->features();
    // A marca vem antes da resposta do sistema: uma queda no meio não exige pedir de novo.
    executor_.cancel(screenTimer_);
    features.mark(Feature::Screen, true);
    if (snapshot_.screenPhase == ScreenPhase::Asking) return;
    if (snapshot_.screenPhase == ScreenPhase::Open) return presentScreen();
    if (!snapshot_.abilities.available[index(Feature::Screen)]) return;
    // Bloqueado, o GNOME recusa uma tela nova, e a janela de autorização do KDE ficaria escondida.
    // No desbloqueio, restore() continua daqui.
    if (presence_ != Presence::Here) return features.deny(Feature::Screen, Reason::Locked);
    snapshot_.screenPhase = ScreenPhase::Asking;
    const std::uint64_t serial = ++screenSerial_;
    const auto deliver = [this, serial](std::function<void()> task) {
        post([this, serial, task = std::move(task)] {
            if (serial == screenSerial_) task();
        });
    };
    askedTouch_ = snapshot_.abilities.available[index(Feature::Touch)] &&
                  (features.status(Feature::Touch).wanted || common_.settings().touchWithScreen);
    VirtualScreen::Events events;
    events.opened = [this, deliver] { deliver([this] { screenOpened(); }); };
    events.closed = [this, deliver](Reason reason) {
        deliver([this, reason] { screenClosed(reason); });
    };
    events.frame = [this](Bytes&& annexB, Micros captured, bool keyframe) {
        sendFrame(std::move(annexB), captured, keyframe);
    };
    events.congested = [this] {
        return session_.use([](Session& current) {
            return current.transport().backlog(StreamId::Screen) > kMaxBacklog;
        });
    };
    events.arranged = [this, deliver](const VirtualScreen::Arrangement& result) {
        deliver([this, result] { screenArranged(result); });
    };
    events.mirrored = [this, deliver](bool on) { deliver([this, on] { screenMirrored(on); }); };
    screen_ = platform_->openScreen(askedTouch_, std::move(events));
    if (!screen_) return screenClosed(Reason::Unsupported);
    publish();
}

void HostSession::screenOpened() {
    snapshot_.screenPhase = ScreenPhase::Open;
    if (TouchInjector* injector = screen_->touch()) {
        touch_ = std::make_unique<TouchReceiver>(*injector);
    }
    snapshot_.touchGranted = touch_ != nullptr;
    arranged_ = false;
    presentScreen();
    publish();
}

void HostSession::screenArranged(const VirtualScreen::Arrangement& result) {
    snapshot_.screenOutput = result.output;
    // Com outro lugar já pedido, a resposta que interessa ainda vem.
    if (snapshot_.preferences.placement == result.requested) {
        snapshot_.misplaced = !result.settled;
        // O pedido pode ter sido só um lado ou nenhum; o que o ambiente fez diz o ponto exato.
        if (result.settled) snapshot_.preferences.placement = result.settled;
        if (result.adjusted) savePreferences();
    }
    publish();
}

void HostSession::screenMirrored(bool on) {
    snapshot_.mirrored = on;
    if (on) {
        snapshot_.screenOutput.clear();
        snapshot_.misplaced = false;
    }
    if (std::exchange(snapshot_.preferences.mirrored, on) != on) savePreferences();
    publish();
}

void HostSession::screenClosed(Reason reason) {
    log::info("host", "tela virtual encerrada ({})", toString(reason));
    // Atrás da tela de bloqueio, quem a encerrou foi o ambiente, e ela volta no desbloqueio.
    if (presence_ != Presence::Here) reason = Reason::Locked;
    if (Session* session = session_.get()) session->features().deny(Feature::Screen, reason);
    closeScreen(reason);
    if (reason == Reason::Revoked) {
        // Quem parou pelo indicador do sistema também desmarcou a tela. Se foi o serviço de mídia
        // que caiu, startOver() chega antes deste prazo.
        screenTimer_ = executor_.postAfter(kScreenLoss, [this] {
            common_.trust.decide(device_, Feature::Screen,
                                 [](Choice& choice) { choice.wanted = false; });
            if (Session* session = session_.get()) session->features().mark(Feature::Screen, false);
        });
    }
    publish();
}

// Fecha as portas antes de desmontar: nenhum quadro ou toque passa enquanto a tela se desfaz.
void HostSession::closeScreen(Reason reason) {
    if (Session* session = session_.get()) {
        // Sem tela o toque só espera por ela. Recusada na janela do sistema, ela leva o toque junto;
        // refeita só para concedê-lo, ainda não responde a quem o pediu.
        if (reason != Reason::Replaced) {
            const bool refused = reason == Reason::PermissionDenied;
            session->features().turnOff(Feature::Touch, refused ? reason : Reason::None);
        }
        session->features().turnOff(Feature::Screen, reason);
    }
    stopStream();
    rememberPlacement();
    ++screenSerial_;
    touch_.reset();
    screen_.reset();
    quality_.reset();
    snapshot_.screenPhase = ScreenPhase::Closed;
    snapshot_.touchGranted = false;
    snapshot_.screenOutput.clear();
    snapshot_.misplaced = false;
    snapshot_.mirrored = false;
    snapshot_.screen = {};
    snapshot_.quality = {};
}

void HostSession::presentScreen() {
    Session* session = session_.get();
    if (session == nullptr || session->state() != SessionState::Active ||
        snapshot_.screenPhase != ScreenPhase::Open) {
        return;
    }
    stopStream();
    const Size display = displayFor(snapshot_.device);
    std::vector<VideoLevel> levels =
        screenLevels(snapshot_.preferences.profile, snapshot_.device.refreshHz);
    const std::uint32_t reference = referenceBitrate(display, levels.front().fps, snapshot_.route);
    if (quality_) {
        // Girar o aparelho ou voltar de uma pausa não melhora a rede: o que já se sabe dela fica.
        quality_->reconfigure(display, reference, std::move(levels));
    } else {
        quality_.emplace(display, reference, std::move(levels));
        quality_->setThermal(executor_.clock().now(), thermal_);
    }
    const VideoTarget& target = quality_->target();
    snapshot_.screen = {++generation_, ++layout_, display, target.video, target.fps};
    session->features().turnOn(Feature::Screen);
    session->setScreenGeneration(generation_);
    if (touch_) touch_->setLayout(layout_);
    // A captura espera o aparelho preparar o decodificador: assim o primeiro quadro, que é de
    // referência, nunca se perde.
    awaitingAck_ = true;
    session->send(snapshot_.screen);
    publish();
    restoreTouch();
}

// O tamanho certo mudou, por um giro ou por uma preferência. Uma tela desligada continua assim e se
// ajusta quando voltar.
void HostSession::refitScreen() {
    const bool on = snapshot_.features[index(Feature::Screen)].state == FeatureState::On;
    if (on && snapshot_.screen.display != displayFor(snapshot_.device)) presentScreen();
}

void HostSession::startStream() {
    awaitingAck_ = false;
    const VideoTarget& target = quality_->target();
    streamGeneration_ = generation_;
    // Antes da imagem, para a saída já nascer no lugar.
    if (!std::exchange(arranged_, true)) {
        // Fica nas preferências desde já para a janela mostrar o que está em uso.
        snapshot_.preferences.placement = placementFor(snapshot_.screen.display);
        screen_->arrange(*snapshot_.preferences.placement);
    }
    screen_->start({snapshot_.screen.display, target.video, target.fps, target.bitrate,
                    snapshot_.preferences.mirrored});
    streaming_ = true;
    applyQuality();
}

void HostSession::stopStream() {
    awaitingAck_ = false;
    if (std::exchange(streaming_, false)) screen_->stop();
}

void HostSession::applyQuality() {
    Session* session = session_.get();
    if (session == nullptr || !quality_) return;
    const VideoTarget& target = quality_->target();
    if (streaming_) {
        screen_->setVideo(target.video, target.fps);
        screen_->setBitrate(target.bitrate);
    }
    session->transport().setTargetBitrate(StreamId::Screen, target.bitrate);
    snapshot_.quality = {StreamId::Screen, target.level,   target.video,
                         target.fps,       target.bitrate, target.cause};
    session->send(snapshot_.quality);
    publish();
}

void HostSession::sendFrame(Bytes&& annexB, Micros captured, bool keyframe) {
    session_.use([&](Session& session) {
        Message message;
        message.stream = StreamId::Screen;
        message.generation = streamGeneration_;
        message.captureUs = static_cast<std::uint64_t>(captured.count());
        message.keyframe = keyframe;
        message.payload = std::move(annexB);
        return session.sendMedia(std::move(message));
    });
}

void HostSession::keyframe() {
    const Micros now = executor_.clock().now();
    // Pedidos em sequência viram um só: cada quadro de referência é uma rajada na rede. Quem
    // pediu repete enquanto não receber.
    if (!streaming_ || now - lastKeyframe_ < kKeyframeInterval) return;
    lastKeyframe_ = now;
    screen_->requestKeyframe();
}

void HostSession::rememberPlacement() {
    if (!screen_ || !arranged_) return;
    const auto current = screen_->placement();
    if (!current || snapshot_.preferences.placement == current) return;
    snapshot_.preferences.placement = current;
    savePreferences();
}

// ---- Eventos da sessão ----

void HostSession::onSessionMessage(const msg::SessionMessage& message) {
    if (const auto* device = std::get_if<msg::DeviceCapabilities>(&message)) {
        snapshot_.device = *device;
        setPhase(HostPhase::Connected);
        // O perfil fica guardado aqui; sem este aviso, o painel do aparelho mostraria outro.
        session_.get()->send(msg::ProfileUpdate{snapshot_.preferences.profile});
        restore();
        publish();
    } else if (const auto* ack = std::get_if<msg::ScreenConfigAck>(&message)) {
        if (awaitingAck_ && ack->layout == layout_) startStream();
    } else if (const auto* report = std::get_if<msg::ReceiverReport>(&message)) {
        if (report->stream != StreamId::Screen) return;
        const StreamMetrics& sent = session_.get()->metrics().of(StreamId::Screen);
        Transport& transport = session_.get()->transport();
        std::optional<LinkSample> sample =
            screenLink_.add(*report, sent.bytes, transport.takeSendStats(StreamId::Screen));
        if (!sample || !streaming_) return;
        sample->encodeLoad = screen_->encodeLoad();
        snapshot_.metrics.latencyMs = report->latencyUs / 1000.0;
        snapshot_.metrics.lossRatio = sample->lossRatio;
        const bool changed = quality_->update(executor_.clock().now(), *sample);
        transport.setLinkLimit(StreamId::Screen, quality_->limit());
        if (changed) applyQuality();
    } else if (const auto* wanted = std::get_if<msg::KeyframeRequest>(&message)) {
        if (wanted->stream == StreamId::Screen) keyframe();
    } else if (const auto* profile = std::get_if<msg::ProfileUpdate>(&message)) {
        if (profile->profile != snapshot_.preferences.profile) setProfile(profile->profile);
    } else if (const auto* camera = std::get_if<msg::CameraConfig>(&message)) {
        snapshot_.camera = *camera;
        snapshot_.cameraMaxHeight = camera->maxHeight;
        const auto rotation = rotationFromDegrees(camera->rotationDegrees);
        if (camera_ && rotation) camera_->setRotation(*rotation);
        publish();
    } else if (const auto* panel = std::get_if<msg::PanelChanged>(&message)) {
        snapshot_.device.panel = panel->panel;
        snapshot_.device.densityDpi = panel->densityDpi;
        executor_.cancel(panelTimer_);
        panelTimer_ = executor_.postAfter(kPanelSettle, [this] { refitScreen(); });
    } else if (const auto* thermal = std::get_if<msg::ThermalUpdate>(&message)) {
        thermal_ = thermal->status;
        if (quality_ && quality_->setThermal(executor_.clock().now(), thermal_)) applyQuality();
    }
}

void HostSession::onFeatureChanged(Feature feature, FeatureStatus status) {
    const FeatureStatus before = std::exchange(snapshot_.features[index(feature)], status);
    const bool on = status.state == FeatureState::On;
    // Antes de haver sessão, a marca é a que acabou de ser lida.
    if (session_.get() != nullptr && ownerOf(feature) == Role::Host &&
        status.wanted != before.wanted) {
        common_.trust.decide(device_, feature,
                             [&](Choice& choice) { choice.wanted = status.wanted; });
    }
    if (!on) std::erase(snapshot_.approvals, feature);
    if (on && !attended() && isSensitive(feature)) {
        // O aparelho ligou sem ninguém aqui para ver.
        post([this, feature] {
            Session* session = session_.get();
            if (session != nullptr && !attended()) session->features().turnOff(feature, pause());
        });
    }
    switch (feature) {
    case Feature::Screen:
        if (on) break;
        // O aparelho pode só ter ido para segundo plano: a saída fica, com as janelas no lugar.
        stopStream();
        // Quem encerra a conexão não desmarca a tela, e é finishSession() que desmonta tudo.
        if (status.reason != Reason::UserRequest || status.wanted) break;
        // Desligada por escolha, ela sai: ninguém veria as janelas nem o ponteiro que ficassem lá.
        post([this, serial = screenSerial_] {
            const bool back = snapshot_.features[index(Feature::Screen)].state == FeatureState::On;
            if (back || serial != screenSerial_) return;
            closeScreen(Reason::UserRequest);
            publish();
        });
        break;
    case Feature::Touch:
        if (touch_) touch_->setEnabled(on);
        break;
    case Feature::Playback: listen(on); break;
    case Feature::Microphone: hear(on); break;
    case Feature::Camera:
        if (!camera_) break;
        cameraFailedAt_.reset();
        camera_->setOpen(on);
        // O primeiro quadro, o único inteiro, pode ter chegado antes de o decodificador abrir.
        if (on) session_.get()->send(msg::KeyframeRequest{StreamId::Camera});
        break;
    }
    publish();
}

void HostSession::onApprovalNeeded(Feature feature) {
    FeatureBoard& features = session_.get()->features();
    if (feature == Feature::Touch) {
        // Controlar o computador depende de quem está nele, que só precisa permitir uma vez.
        if (features.status(feature).wanted || common_.trust.choice(device_, feature).allowed) {
            return enableTouch();
        }
        snapshot_.approvals.push_back(feature);
        publish();
    } else if (feature == Feature::Screen) {
        // A janela do sistema já pede a autorização quando a saída ainda não existe.
        openScreen();
    } else {
        // Só chega ao aparelho o som que a pessoa mandar para este dispositivo de saída.
        features.resolveApproval(feature, true);
    }
}

void HostSession::onSuspended() {
    lostAt_ = executor_.clock().now();
    stopStream();
    listen(false);
    setPhase(HostPhase::Suspended, Reason::LinkLost);
}

void HostSession::onResumed() {
    lostAt_.reset();
    const FeatureBoard& features = session_.get()->features();
    listen(features.isOn(Feature::Playback));
    setPhase(HostPhase::Connected);
    if (features.isOn(Feature::Screen)) presentScreen();
    restore();
}

void HostSession::onSessionClosed(Reason reason) {
    // A sessão ainda está na pilha de chamadas; o desmonte fica para a próxima tarefa.
    post([this, reason, serial = sessionSerial_] {
        if (serial == sessionSerial_) finishSession(reason);
    });
}

void HostSession::onTouchData(BytesView data) {
    if (!touch_) return;
    if (touch_->receive(data, executor_.clock().now())) return deliverTouch();
    log::warn("host", "evento de toque inválido");
    session_.get()->close(Reason::ProtocolError);
}

void HostSession::deliverTouch() {
    executor_.cancel(touchTimer_);
    if (!touch_) return;
    const Micros now = executor_.clock().now();
    if (const auto next = touch_->deliver(now)) {
        touchTimer_ = executor_.postAfter(*next - now, [this] { deliverTouch(); });
    }
}

void HostSession::onMedia(Message&& message) {
    if (message.stream == StreamId::Microphone) {
        microphone_.push(message, SteadyClock::instance().now());
    } else if (message.stream == StreamId::Camera && camera_) {
        camera_->push(message.payload);
    }
}

void HostSession::onKeyframeNeeded(StreamId stream) {
    if (stream == StreamId::Screen) post([this] { keyframe(); });
}

// ---- Estado ----

// Só o que é da sessão: o número e a marca do cabo são do motor.
void HostSession::savePreferences() {
    common_.updateSettings([this](HostSettings& settings) {
        DevicePreferences& saved = settings.devices[snapshot_.deviceId];
        saved.profile = snapshot_.preferences.profile;
        saved.orientation = snapshot_.preferences.orientation;
        saved.placement = snapshot_.preferences.placement;
        saved.mirrored = snapshot_.preferences.mirrored;
    });
}

void HostSession::setPhase(HostPhase phase, Reason reason) {
    snapshot_.phase = phase;
    snapshot_.reason = reason;
    publish();
}

void HostSession::publish() {
    common_.sessionChanged(device_, snapshot_);
}

void HostSession::refreshMetrics() {
    if (!platform_->intact()) return startOver();
    metricsTimer_ = executor_.postAfter(kMetricsInterval, [this] { refreshMetrics(); });
    const SessionMetrics& metrics = session_.get()->metrics();
    const Micros now = executor_.clock().now();
    HostMetrics& view = snapshot_.metrics;
    view.screenFps = metrics.of(StreamId::Screen).unitRate.perSecond(now);
    view.screenMbps = metrics.of(StreamId::Screen).byteRate.perSecond(now) * 8.0 / 1e6;
    view.cameraFps = metrics.of(StreamId::Camera).unitRate.perSecond(now);
    view.rttMs = metrics.rttMs.percentiles().p50;
    view.encodeMs = streaming_ ? screen_->encodeLoad() * 1000.0 / quality_->target().fps : 0.0;
    publish();
}

std::string HostSession::exportMetrics() {
    auto report = std::make_shared<std::promise<std::string>>();
    auto answer = report->get_future();
    post([this, report = std::move(report)] {
        Session* session = session_.get();
        if (session == nullptr) {
            report->set_value({});
            return;
        }
        MetricsContext context;
        context.version = MD_VERSION;
        context.role = Role::Host;
        context.route = snapshot_.route;
        context.profile = snapshot_.preferences.profile;
        context.display = snapshot_.screen.display;
        context.video = snapshot_.quality.video;
        context.encoder = snapshot_.abilities.encoder;
        for (const Feature feature : kAllFeatures) {
            context.features[index(feature)] = snapshot_.features[index(feature)].state;
        }
        report->set_value(md::exportMetrics(session->metrics(), context, executor_.clock().now()));
    });
    try {
        return answer.get();
    } catch (const std::future_error&) {
        return {}; // desligada do motor antes de responder
    }
}

} // namespace md
