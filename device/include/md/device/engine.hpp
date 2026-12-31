// Motor do aparelho: conexão, consentimento e fluxos, sem nada específico de Android. A interface
// recebe um retrato completo do estado a cada mudança e devolve apenas intenções da pessoa.
#pragma once

#include <array>
#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <thread>
#include <vector>

#include "md/core/executor.hpp"
#include "md/core/quality.hpp"
#include "md/core/session.hpp"
#include "md/core/session_slot.hpp"
#include "md/core/touch.hpp"
#include "md/media/audio_receiver.hpp"
#include "md/media/audio_sender.hpp"
#include "md/transport/link.hpp"
#include "md/transport/trust_store.hpp"

namespace md {

// Etapa da conexão vista pelo aparelho.
enum class DevicePhase : std::uint8_t {
    Idle,
    Connecting,
    ComparingCode, // aguardando a pessoa conferir o número
    AwaitingHost,  // aguardando confirmação no PC
    Connected,
    Suspended, // o PC parou de responder há pouco
    Reconnecting,
};
[[nodiscard]] std::string_view toString(DevicePhase phase);

// Lente e altura máxima escolhidas pela pessoa.
struct CameraPreference {
    bool front = true;
    std::int32_t maxHeight = 720;
    friend bool operator==(const CameraPreference&, const CameraPreference&) = default;
};

// Tudo o que a interface precisa mostrar.
struct DeviceSnapshot {
    DevicePhase phase = DevicePhase::Idle;
    RouteKind route = RouteKind::Lan;
    std::string hostName;
    std::string hostId;      // impressão digital do PC autenticado, em hexadecimal
    std::string hostAddress; // só pela rede; permite reconectar sem novo QR Code
    std::string pairingCode;
    Reason reason = Reason::None; // por que a última sessão ou tentativa terminou
    std::array<FeatureStatus, kFeatureCount> features{};
    std::vector<Feature> approvals; // sensores que o PC pediu e aguardam resposta
    msg::HostCapabilities host;
    msg::ScreenConfig screen;
    msg::QualityNotice quality;
    CameraPreference camera;
    QualityProfile profile = QualityProfile::Automatic;
    double latencyMs = 0.0;
    double rttMs = 0.0;
};
[[nodiscard]] std::string toJson(const DeviceSnapshot& snapshot);

// Como a câmera deve funcionar agora.
struct CameraPlan {
    std::uint32_t epoch = 0;
    Size video;
    std::int32_t fps = 30;
    std::uint32_t bitrate = 0;
    bool front = true;
    friend bool operator==(const CameraPlan&, const CameraPlan&) = default;
};

// Um PC pareado e onde ele atendeu da última vez.
struct KnownHost {
    Fingerprint id{};
    Endpoint address;
    friend bool operator==(const KnownHost&, const KnownHost&) = default;
};

// Recursos do sistema operacional. Salvo indicação, chamado no executor do motor.
class DevicePlatform {
  public:
    DevicePlatform() = default;
    DevicePlatform(const DevicePlatform&) = delete;
    DevicePlatform& operator=(const DevicePlatform&) = delete;
    virtual ~DevicePlatform() = default;

    virtual void snapshotChanged(const DeviceSnapshot& snapshot) = 0;
    // Prepara o decodificador para uma nova geometria. O quadro seguinte é de referência.
    virtual void screenConfigured(const msg::ScreenConfig& config) = 0;
    // Thread de rede. Quadro H.264 já autorizado e da geração em vigor.
    virtual void screenFrame(Message&& frame) = 0;
    // Oculta a imagem imediatamente e libera o decodificador.
    virtual void screenStopped() = 0;
    // Vazio fecha a câmera na hora. Mudança só de taxa não exige reabrir.
    virtual void cameraPlanned(const std::optional<CameraPlan>& plan) = 0;
    virtual void cameraKeyframeNeeded() = 0; // qualquer thread
    // Abre ou fecha os dispositivos de som.
    virtual void audioPlanned(bool playback, bool microphone) = 0;
};

// Motor do aparelho: sessão, consentimento dos sensores e encaminhamento da mídia.
class DeviceEngine final : private SessionObserver, private LinkAuthority {
  public:
    // O que o aplicativo entrega: a identidade já aberta e onde gravar os vínculos.
    struct Config {
        Identity identity;
        std::string displayName;
        std::string trustedJson;
        TrustStore::Save saveTrusted;
    };

    DeviceEngine(Config config, DevicePlatform& platform);
    ~DeviceEngine() override;

    // Intenções da pessoa. Podem vir de qualquer thread.
    void setCapabilities(const msg::DeviceCapabilities& capabilities);
    void setDisplayName(const std::string& name);
    void connect(const Endpoint& host, bool allowPairing);
    void connect(const Invite& invite);
    // Conexão por um canal já aberto, como o acessório USB.
    void connect(std::unique_ptr<ByteChannel> channel, bool allowPairing);
    // Enquanto não houver sessão, avisa a estes PCs que o aparelho está por perto, e eles podem
    // chamá-lo. Vazio deixa de avisar.
    void standBy(std::vector<KnownHost> hosts);
    void disconnect();
    void answerPairing(bool accepted);
    void setFeature(Feature feature, bool on);
    // Quem permite permite de vez: o mesmo PC não volta a perguntar.
    void answerApproval(Feature feature, bool approved);
    void askAgain(const Fingerprint& host); // retira a permissão do microfone e da câmera
    // O Android ou outro aplicativo tirou um recurso deste aparelho. Os dois lados ficam sabendo o
    // motivo, e a função continua marcada, a menos que a permissão tenha sido negada.
    void interrupted(Feature feature, Reason reason);
    void stopSharing(); // desliga e desmarca microfone, câmera e toque de uma vez
    void setCameraPreference(CameraPreference preference);
    void setProfile(QualityProfile profile);
    void forget(const Fingerprint& host);
    [[nodiscard]] std::vector<TrustedPeer> trustedHosts() const { return trust_.list(); }

    // Situação do aparelho.
    void setForeground(bool foreground);
    void setPanel(Size panel, std::int32_t densityDpi);
    void setThermal(std::int32_t status);
    // Área da tela que mostra a imagem, em pixels, para traduzir os toques.
    void setView(Size view);
    void setCameraRotation(std::int32_t degrees);

    // Mídia.
    void touch(std::vector<TouchSample> samples);
    void cancelTouch();
    bool sendCameraFrame(std::uint32_t epoch, Bytes&& annexB, Micros captured, bool keyframe);
    // `presented` é o instante, no SteadyClock, em que o quadro apareceu.
    void framePresented(std::uint64_t captureUs, Micros presented);
    void requestScreenKeyframe();
    [[nodiscard]] AudioReceiver& playback() { return playback_; }
    [[nodiscard]] AudioSender& microphone() { return microphone_; }

  private:
    // Uma tentativa de conexão em andamento, que roda em thread própria.
    struct Attempt;
    struct Outcome;
    // O aviso a um dos PCs. Sem `attempt`, espera a hora de tentar de novo.
    struct Vigil {
        std::shared_ptr<Attempt> attempt;
        Executor::TimerId retry = 0;
    };
    using OpenChannel = std::function<std::shared_ptr<ByteChannel>()>;

    void beginLan(const Endpoint& host, ContactRequest request, bool returning = false);
    // Sem endereço, o canal é o cabo.
    void begin(OpenChannel open, std::optional<Endpoint> address, ContactRequest request,
               bool returning = false);
    void cancelAttempt();
    void joinRetired();
    void updateVigils();
    void watch(const KnownHost& host);
    void vigilEnded(const KnownHost& host, const std::shared_ptr<Attempt>& attempt, bool called);
    void runAttempt(const std::shared_ptr<Attempt>& attempt, const OpenChannel& open,
                    const std::optional<Endpoint>& address, const ContactRequest& request);
    void finishAttempt(const std::shared_ptr<Attempt>& attempt,
                       const std::shared_ptr<Outcome>& outcome);
    void scheduleReconnect(Reason reason);
    [[nodiscard]] bool awaitingUnlock() const {
        return snapshot_.phase == DevicePhase::Reconnecting && snapshot_.reason == Reason::Locked;
    }
    void endSession(Reason reason);
    // Religa o que uma pessoa deixou marcado e algo interrompeu. O que é do PC vira pedido.
    void restore();
    void setPhase(DevicePhase phase, Reason reason = Reason::None);
    void publish();
    void applyAudio();
    void applyCamera();
    void describeCamera();
    // Depois de uma emergência térmica a câmera, que é o recurso que mais aquece, não pode ser ligada.
    [[nodiscard]] bool tooHotFor(Feature feature) const {
        return feature == Feature::Camera && overheated_;
    }
    void cancelContacts();
    void applyScreen(const msg::ScreenConfig& config);
    void updateViewport();
    void refreshMetrics();
    void post(std::function<void()> task);

    // LinkAuthority: chamado na thread da tentativa.
    [[nodiscard]] bool isTrusted(const Fingerprint& peer) override;
    void forgotten(const Fingerprint& peer) override;
    [[nodiscard]] bool trust(const Fingerprint& peer, const std::string& name) override;
    void askPairing(const std::string& name, const std::string& code,
                    std::function<void(bool)> answer) override;
    void dismissPairing() override;

    // SessionObserver.
    void onSessionMessage(const msg::SessionMessage& message) override;
    void onFeatureChanged(Feature feature, FeatureStatus status) override;
    void onApprovalNeeded(Feature feature) override;
    void onSuspended() override;
    void onResumed() override;
    void onSessionClosed(Reason reason) override;
    void onTouchData(BytesView /*data*/) override {}
    void onMedia(Message&& message) override;
    void onKeyframeNeeded(StreamId stream) override;

    DevicePlatform& platform_;
    const Identity identity_;
    TrustStore trust_;
    std::string displayName_;
    msg::DeviceCapabilities capabilities_;
    DeviceSnapshot snapshot_;

    std::shared_ptr<Attempt> attempt_;
    std::vector<std::shared_ptr<Attempt>> retired_; // encerradas, com a thread por recolher
    std::vector<KnownHost> nearbyHosts_;
    std::map<Fingerprint, Vigil> vigils_;
    std::function<void(bool)> pairingAnswer_;
    SessionSlot session_;
    std::uint64_t sessionSerial_ = 0; // distingue uma sessão da anterior em tarefas atrasadas
    Fingerprint hostId_{};
    std::optional<Endpoint> lastHost_; // endereço da sessão atual ou perdida; vazio no cabo
    bool established_ = false;         // chegou a funcionar: só então vale a pena insistir
    bool awaitingPerson_ = false;      // a retomada espera o aplicativo voltar à frente
    std::size_t reconnects_ = 0;
    Executor::TimerId reconnectTimer_ = 0;
    Executor::TimerId metricsTimer_ = 0;

    bool foreground_ = true;
    // Marcas da última sessão. Só servem a um PC de versão anterior, que não lembra das dele.
    std::array<bool, kFeatureCount> lastWanted_{};
    bool playbackOpen_ = false;
    bool microphoneOpen_ = false;
    Size view_;
    std::int32_t cameraRotation_ = 0;
    std::int32_t thermal_ = 0;
    bool overheated_ = false;
    TouchEncoder touch_;
    std::optional<VideoQualityController> cameraQuality_;
    LinkMeter cameraLink_;
    std::optional<CameraPlan> cameraPlan_;

    AudioReceiver playback_{2};
    AudioSender microphone_;
    // Último membro: para de executar tarefas antes de qualquer outro ser destruído.
    ThreadExecutor executor_{"motor"};
};

} // namespace md
