// Sessão autenticada entre Host e aparelho, igual nos dois lados e nos dois transportes.
#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>

#include "md/core/clock_sync.hpp"
#include "md/core/executor.hpp"
#include "md/core/features.hpp"
#include "md/core/messages.hpp"
#include "md/core/metrics.hpp"
#include "md/core/touch.hpp"
#include "md/core/transport.hpp"
#include "md/core/types.hpp"

namespace md {

// Suspensa, a sessão espera o par voltar: nenhuma mídia passa, e a tela continua reservada.
enum class SessionState : std::uint8_t { Connecting, Active, Suspended, Closed };

// Reações específicas de cada lado. Salvo indicação, os métodos rodam no executor da sessão.
class SessionObserver {
  public:
    SessionObserver() = default;
    SessionObserver(const SessionObserver&) = delete;
    SessionObserver& operator=(const SessionObserver&) = delete;
    virtual ~SessionObserver() = default;

    // Mensagens que a sessão não resolve sozinha, a começar pelas capacidades do par.
    virtual void onSessionMessage(const msg::SessionMessage& message) = 0;
    virtual void onFeatureChanged(Feature feature, FeatureStatus status) = 0;
    virtual void onApprovalNeeded(Feature feature) = 0;
    // O par parou de responder: ocultar imagem, calar áudio e soltar contatos imediatamente.
    virtual void onSuspended() = 0;
    virtual void onResumed() = 0;
    // A sessão ainda está em uso durante esta chamada: destrua-a depois, por meio do executor.
    virtual void onSessionClosed(Reason reason) = 0;
    virtual void onTouchData(BytesView data) = 0;

    // Chamados em threads do transporte, já filtrados pela porta de autorização.
    virtual void onMedia(Message&& message) = 0;
    virtual void onKeyframeNeeded(StreamId stream) = 0;
};

// Deve ser criada, usada e destruída no executor, exceto pelos métodos marcados.
class Session final : private TransportListener {
  public:
    Session(Role role, Executor& executor, std::unique_ptr<Transport> transport,
            SessionObserver& observer);
    ~Session() override;

    // Abre o transporte e apresenta as capacidades deste lado.
    void start(msg::SessionMessage ownCapabilities);
    // Avisa o par e encerra. O observador recebe onSessionClosed uma única vez.
    void close(Reason reason);

    // Qualquer thread.
    bool send(const msg::SessionMessage& message);
    bool sendTouch(const TouchFrame& frame);
    // `message.generation` deve ser a época ou geração em vigor quando os dados foram capturados.
    bool sendMedia(Message&& message);
    // Registra a apresentação de um quadro, para medir a latência de ponta a ponta.
    void notePresented(StreamId stream, std::uint64_t captureUs, Micros presented);
    // Geração da tela aceita: a que o Host produz ou a que o aparelho acabou de configurar.
    void setScreenGeneration(std::uint32_t generation) { screenGeneration_ = generation; }
    [[nodiscard]] std::optional<Micros> toLocalTime(std::uint64_t remoteUs) const;
    [[nodiscard]] SessionMetrics& metrics() { return metrics_; }
    [[nodiscard]] Transport& transport() { return *transport_; }

    [[nodiscard]] FeatureBoard& features() { return features_; }
    [[nodiscard]] SessionState state() const { return state_; }

  private:
    // Medição de um fluxo de vídeo recebido, enviada periodicamente a quem o produz.
    struct VideoReception {
        std::mutex mutex;
        Micros lastArrival{0};
        double latencyUs = 0.0;
    };

    void onTransportReady() override;
    void onControl(BytesView data) override;
    void onFeedback(BytesView data) override;
    void onTouch(BytesView data) override;
    void onMedia(Message&& message) override;
    void onKeyframeNeeded(StreamId stream) override;
    void onTransportClosed(Reason reason) override;

    void post(std::function<void()> task);
    void sendFeedback(const msg::SessionMessage& message);
    void receive(std::optional<msg::SessionMessage> message);
    void handle(const msg::SessionMessage& message);
    void markAlive();
    void tick();
    void sendReport(StreamId stream);
    void suspend();
    void finish(Reason reason);
    [[nodiscard]] bool gateAccepts(StreamId stream, std::uint32_t generation) const;
    [[nodiscard]] VideoReception& reception(StreamId stream) {
        return stream == StreamId::Camera ? cameraReception_ : screenReception_;
    }

    const Role role_;
    Executor& executor_;
    std::unique_ptr<Transport> transport_;
    SessionObserver& observer_;
    FeatureBoard features_;
    SessionMetrics metrics_;
    std::optional<msg::SessionMessage> ownCapabilities_;

    std::atomic<SessionState> state_{SessionState::Connecting};
    std::atomic<std::uint32_t> screenGeneration_{0};
    std::atomic<int> pendingInput_{0};
    std::atomic<bool> transportOpen_{false};
    bool peerKnown_ = false;
    Micros lastHeard_{0};
    Micros lastTick_{0};
    Micros suspendedAt_{0};
    Executor::TimerId tickTimer_ = 0;
    unsigned ticks_ = 0;

    mutable std::mutex clockMutex_;
    ClockSync clockSync_;
    VideoReception screenReception_;
    VideoReception cameraReception_;

    // Invalida tarefas que ainda estejam no executor quando a sessão for destruída.
    std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
};

} // namespace md
