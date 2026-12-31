// Um aparelho conectado: tela, toque, som, voz e câmera dele. Cada um tem a própria thread, para que
// um aparelho lento ou uma pergunta sem resposta não segurem os outros.
#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "md/core/executor.hpp"
#include "md/core/quality.hpp"
#include "md/core/session.hpp"
#include "md/core/session_slot.hpp"
#include "md/core/touch.hpp"
#include "md/host/platform.hpp"
#include "md/host/settings.hpp"
#include "md/media/audio_receiver.hpp"
#include "md/media/audio_sender.hpp"
#include "md/transport/identity.hpp"

namespace md {

struct HostCommon;

// Etapa da conexão vista pelo computador.
enum class HostPhase : std::uint8_t {
    Idle,
    Connecting, // aparelho aceito, sessão abrindo
    Connected,
    Suspended, // o aparelho parou de responder há pouco
    Waiting,   // a conexão caiu; a tela fica reservada por alguns segundos
};
[[nodiscard]] std::string_view toString(HostPhase phase);

// Situação da saída virtual, que depende de autorização na janela do próprio sistema.
enum class ScreenPhase : std::uint8_t { Closed, Asking, Open };
[[nodiscard]] std::string_view toString(ScreenPhase phase);

// Medidas da sessão, atualizadas uma vez por segundo.
struct HostMetrics {
    double screenFps = 0.0;
    double screenMbps = 0.0;
    double latencyMs = 0.0;
    double rttMs = 0.0;
    double lossRatio = 0.0;
    double cameraFps = 0.0;
    double encodeMs = 0.0;
};

// Tudo o que a interface precisa mostrar de um aparelho.
struct SessionSnapshot {
    std::string deviceId;
    std::string deviceName;
    std::int32_t number = 0; // o mesmo de DevicePreferences
    HostPhase phase = HostPhase::Idle;
    RouteKind route = RouteKind::Lan;
    std::string origin;           // a porta do cabo por onde ele chegou; vazia na rede
    Reason reason = Reason::None; // por que a última sessão dele terminou
    std::array<FeatureStatus, kFeatureCount> features{};
    std::vector<Feature> approvals; // pedidos do aparelho que aguardam resposta
    HostAbilities abilities;        // traz os nomes que os programas veem
    ScreenPhase screenPhase = ScreenPhase::Closed;
    bool touchGranted = false; // o ambiente permite tocar na saída
    std::string screenOutput;  // nome da saída na área de trabalho; vazio até ela ser posicionada
    bool misplaced = false;    // o ambiente não deixou a saída no lugar pedido
    bool mirrored = false;     // a saída repete outra tela, e por isso não tem lugar próprio
    msg::ScreenConfig screen;
    msg::QualityNotice quality;
    msg::CameraConfig camera;
    msg::DeviceCapabilities device;
    std::int32_t cameraMaxHeight = 720;
    DevicePreferences preferences;
    HostMetrics metrics;
};

// Um aparelho já reconhecido, com a conexão pronta para virar sessão.
struct Arrival {
    std::unique_ptr<Transport> transport;
    Fingerprint peer{};
    std::string name;
    RouteKind route = RouteKind::Lan;
    std::string origin;
    bool resume = false; // o aparelho voltou por conta própria
};

// Da admissão do aparelho à devolução da tela. O objeto continua depois do fim, e a volta do mesmo
// aparelho o reaproveita. Os métodos públicos podem ser chamados de qualquer thread.
class HostSession final : private SessionObserver {
  public:
    HostSession(HostCommon& common, std::shared_ptr<HostPlatform> platform,
                const Fingerprint& device, std::int32_t number);
    ~HostSession() override;

    void adopt(std::shared_ptr<Arrival> arrival);
    // Encerra e devolve tudo o que era do aparelho. `done` roda quando não restar nada.
    void end(Reason reason, std::function<void()> done = {});
    // Encerra e se desliga do motor, que pode terminar antes de todos largarem este objeto. Daqui em
    // diante, os pedidos não têm efeito.
    void retire();

    // Intenções da pessoa no computador.
    void setFeature(Feature feature, bool on);
    // Quem permite permite de vez: o mesmo aparelho não volta a perguntar.
    void answerApproval(Feature feature, bool approved);
    void stopSharing(); // desliga e desmarca toque, microfone e câmera de uma vez
    void setProfile(QualityProfile profile);
    void setOrientation(Orientation orientation);
    void setCamera(bool front, std::int32_t maxHeight);
    // Só volta com o pedido na fila da área de trabalho: o lugar de uma tela depende do das outras, e
    // pedidos a dois aparelhos não podem trocar de ordem. Não chamar da thread da sessão.
    void arrange(Placement placement);

    // Situação do computador.
    void setPresence(Presence presence);
    void setWatched(bool watched);
    void settingsChanged();

    // Pico da voz recebida, entre 0 e 1.
    [[nodiscard]] float microphoneLevel() const { return microphonePeak_; }
    // Relatório técnico sem dados pessoais. Vazio sem sessão. Não chamar da thread da sessão.
    [[nodiscard]] std::string exportMetrics();

  private:
    void begin(Arrival& arrival);
    void endSession(Reason reason);
    void finishSession(Reason reason);
    void conclude(Reason reason);
    void startOver();
    void dropResources();
    void release(bool mayReturn);

    void openScreen();
    void screenOpened();
    void screenClosed(Reason reason);
    void screenArranged(const VirtualScreen::Arrangement& result);
    void screenMirrored(bool on);
    void closeScreen(Reason reason);
    void presentScreen();
    void refitScreen();
    void startStream();
    void stopStream();
    void applyQuality();
    void sendFrame(Bytes&& annexB, Micros captured, bool keyframe);
    void rememberPlacement();
    void keyframe();

    // Religa o que a pessoa deixou marcado e algo interrompeu.
    void restore();
    void restoreTouch();
    // Há alguém diante do PC e uma janela que mostre o que está ligado. Sem isso, toque, microfone
    // e câmera esperam.
    [[nodiscard]] bool attended() const { return watched_ && presence_ == Presence::Here; }
    // O que dizer enquanto eles esperam.
    [[nodiscard]] Reason pause() const {
        return presence_ == Presence::Here ? Reason::None : Reason::Locked;
    }

    void openDevices();
    // O aparelho passou a tocar o som daqui, ou a mandar a voz, ou parou.
    void listen(bool on);
    void hear(bool on);
    void cameraFailed();
    // Entrega a voz a quem grava. Também é consumida pelo medidor quando nenhum programa grava.
    void pullVoice(std::span<float> out);
    void meterVoice();
    void enableTouch();
    // Repassa os toques que já podem chegar ao ambiente e agenda os que ainda esperam.
    void deliverTouch();
    [[nodiscard]] Size displayFor(const msg::DeviceCapabilities& device) const;
    [[nodiscard]] Placement placementFor(Size display) const;
    void savePreferences();
    void setPhase(HostPhase phase, Reason reason = Reason::None);
    void publish();
    void refreshMetrics();
    void post(std::function<void()> task) { executor_.post(std::move(task)); }

    // SessionObserver.
    void onSessionMessage(const msg::SessionMessage& message) override;
    void onFeatureChanged(Feature feature, FeatureStatus status) override;
    void onApprovalNeeded(Feature feature) override;
    void onSuspended() override;
    void onResumed() override;
    void onSessionClosed(Reason reason) override;
    void onTouchData(BytesView data) override;
    void onMedia(Message&& message) override;
    void onKeyframeNeeded(StreamId stream) override;

    HostCommon& common_;
    const std::shared_ptr<HostPlatform> platform_;
    const Fingerprint device_;

    // Daqui em diante, tudo pertence ao executor, salvo o que é atômico.
    SessionSnapshot snapshot_;
    SessionSlot session_;
    // Distingue uma sessão da anterior em tarefas que chegam atrasadas.
    std::uint64_t sessionSerial_ = 0;
    std::uint64_t screenSerial_ = 0;
    std::optional<Micros> lostAt_;
    bool watched_ = true;
    Presence presence_ = Presence::Here;
    std::int32_t thermal_ = 0;
    Executor::TimerId retentionTimer_ = 0;
    Executor::TimerId screenTimer_ = 0; // espera saber por que o ambiente encerrou a tela
    Executor::TimerId panelTimer_ = 0;
    Executor::TimerId metricsTimer_ = 0;

    std::unique_ptr<VirtualScreen> screen_;
    std::unique_ptr<TouchReceiver> touch_;
    Executor::TimerId touchTimer_ = 0;
    std::optional<VideoQualityController> quality_;
    LinkMeter screenLink_;
    std::uint32_t generation_ = 0;
    std::uint32_t layout_ = 0;
    bool awaitingAck_ = false;
    bool streaming_ = false;
    std::atomic<bool> retired_{false};
    bool arranged_ = false;
    bool askedTouch_ = false; // a janela do sistema ofereceu também o toque
    Micros lastKeyframe_{0};
    std::atomic<std::uint32_t> streamGeneration_{0};

    AudioSender playback_;
    AudioReceiver microphone_{1};
    std::atomic<bool> microphoneOpen_{false};
    std::atomic<float> microphonePeak_{0.0F};
    std::atomic<bool> pullingVoice_{false};
    std::atomic<Micros::rep> lastPull_{0};
    Executor::TimerId meterTimer_ = 0;
    std::unique_ptr<AudioDevice> speakers_;
    std::unique_ptr<AudioDevice> microphoneDevice_;
    std::unique_ptr<CameraOutput> camera_;
    std::optional<Micros> cameraFailedAt_;

    // Último membro: para de executar tarefas antes de qualquer outro ser destruído.
    ThreadExecutor executor_{"aparelho"};
};

} // namespace md
