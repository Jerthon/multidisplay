#include "md/core/session.hpp"

#include <algorithm>
#include <type_traits>
#include <utility>

#include "md/core/log.hpp"

namespace md {
namespace {

// Entre relatórios. Quando a rede encolhe, a fila do roteador cresce a cada milissegundo até alguém
// saber.
constexpr Micros kTick{50'000};
// Uma prova de vida a cada tantos. São oito chances antes do prazo de silêncio, para uma rede que
// perde metade dos pacotes não parecer uma rede que caiu.
constexpr unsigned kTicksPerPing = 2;
// Com esse intervalo, a suspensão ocorre sempre antes de 1 s, como exige a seção 9.
constexpr Micros kSilenceLimit{800'000};
// Atraso do próprio relógio que já indica um travamento deste lado, e não uma máquina ocupada.
constexpr Micros kStall{200'000};
constexpr Micros kSuspendLimit{5'000'000};
constexpr Micros kHandshakeLimit{8'000'000};
// Mensagens recebidas e ainda não tratadas. Acima disto o par está inundando a sessão.
constexpr int kMaxPendingInput = 2000;

double toMillis(Micros value) {
    return static_cast<double>(value.count()) / 1000.0;
}

std::uint32_t clampU32(double value) {
    return static_cast<std::uint32_t>(std::clamp(value, 0.0, 4294967295.0));
}

// Fora da fila dos comandos só passa o que não perde o sentido ao chegar fora de ordem.
bool fitsFeedback(const msg::SessionMessage& message) {
    return std::holds_alternative<msg::Ping>(message) ||
           std::holds_alternative<msg::Pong>(message) ||
           std::holds_alternative<msg::ReceiverReport>(message);
}

} // namespace

Session::Session(Role role, Executor& executor, std::unique_ptr<Transport> transport,
                 SessionObserver& observer)
    : role_(role), executor_(executor), transport_(std::move(transport)), observer_(observer),
      features_(
          role, executor.clock(),
          {.send = [this](const msg::SessionMessage& message) { send(message); },
           .changed =
               [this](Feature feature, FeatureStatus status) {
                   // Quem produz descarta o que ainda não saiu assim que a função desliga.
                   if (status.state != FeatureState::On && producerOf(feature) == role_) {
                       transport_->discard(streamOf(feature));
                   }
                   observer_.onFeatureChanged(feature, status);
               },
           .approvalNeeded = [this](Feature feature) { observer_.onApprovalNeeded(feature); }}) {}

Session::~Session() {
    *alive_ = false;
    executor_.cancel(tickTimer_);
    transport_->close();
}

void Session::post(std::function<void()> task) {
    executor_.post([alive = std::weak_ptr<bool>(alive_), task = std::move(task)] {
        // A sessão é destruída no próprio executor, então a verificação não sofre corrida.
        if (const auto token = alive.lock(); token && *token) task();
    });
}

void Session::start(msg::SessionMessage ownCapabilities) {
    ownCapabilities_ = std::move(ownCapabilities);
    lastHeard_ = executor_.clock().now();
    lastTick_ = lastHeard_;
    tickTimer_ = executor_.postAfter(kTick, [this] { tick(); });
    transport_->start(*this);
}

void Session::close(Reason reason) {
    if (state_ == SessionState::Closed) return;
    send(msg::Bye{reason});
    finish(reason);
}

void Session::finish(Reason reason) {
    if (state_ == SessionState::Closed) return;
    // Primeiro as portas, depois o aviso: nenhum dado passa entre as duas coisas.
    features_.closeAll(reason);
    state_ = SessionState::Closed;
    executor_.cancel(tickTimer_);
    log::info("sessão", "encerrada ({})", toString(reason));
    observer_.onSessionClosed(reason);
}

bool Session::send(const msg::SessionMessage& message) {
    if (state_ == SessionState::Closed || !transportOpen_) return false;
    return transport_->sendControl(msg::encode(message));
}

void Session::sendFeedback(const msg::SessionMessage& message) {
    if (state_ == SessionState::Closed || !transportOpen_) return;
    transport_->sendFeedback(msg::encode(message));
}

bool Session::sendTouch(const TouchFrame& frame) {
    if (role_ != Role::Device || !features_.openEpoch(Feature::Touch)) return false;
    metrics_.of(StreamId::Touch).units++;
    return transport_->sendTouch(encodeTouch(frame), frame.droppable());
}

bool Session::gateAccepts(StreamId stream, std::uint32_t generation) const {
    if (state_ != SessionState::Active) return false;
    const auto feature = featureOf(stream);
    if (!feature) return false;
    if (stream == StreamId::Screen) {
        return features_.openEpoch(Feature::Screen).has_value() &&
               generation == screenGeneration_.load(std::memory_order_acquire);
    }
    return features_.accepts(*feature, generation);
}

// Confere a porta a cada envio: a captura ainda entrega um resto depois de a função ser desligada.
bool Session::sendMedia(Message&& message) {
    const auto feature = featureOf(message.stream);
    if (!feature || producerOf(*feature) != role_ ||
        !gateAccepts(message.stream, message.generation)) {
        return false;
    }
    StreamMetrics& stream = metrics_.of(message.stream);
    const Micros now = executor_.clock().now();
    stream.units++;
    stream.bytes += message.payload.size();
    stream.unitRate.add(now);
    stream.byteRate.add(now, static_cast<double>(message.payload.size()));
    if (transport_->sendMedia(std::move(message))) return true;
    stream.dropped++;
    return false;
}

std::optional<Micros> Session::toLocalTime(std::uint64_t remoteUs) const {
    const std::lock_guard lock(clockMutex_);
    return clockSync_.toLocal(Micros{static_cast<Micros::rep>(remoteUs)});
}

void Session::notePresented(StreamId stream, std::uint64_t captureUs, Micros presented) {
    const auto captured = toLocalTime(captureUs);
    if (!captured) return;
    const Micros latency = std::max(presented - *captured, Micros{0});
    metrics_.of(stream).latencyMs.add(toMillis(latency));
    VideoReception& state = reception(stream);
    const std::lock_guard lock(state.mutex);
    const double sample = static_cast<double>(latency.count());
    state.latencyUs = state.latencyUs > 0.0 ? state.latencyUs * 0.9 + sample * 0.1 : sample;
}

void Session::onTransportReady() {
    post([this] {
        transportOpen_ = true;
        lastHeard_ = executor_.clock().now();
        if (ownCapabilities_) send(*ownCapabilities_);
        features_.announceAll();
    });
}

void Session::onControl(BytesView data) {
    receive(msg::decodeSession(data));
}

void Session::onFeedback(BytesView data) {
    auto message = msg::decodeSession(data);
    if (message && !fitsFeedback(*message)) message.reset();
    receive(std::move(message));
}

void Session::receive(std::optional<msg::SessionMessage> message) {
    if (++pendingInput_ > kMaxPendingInput) {
        post([this] { close(Reason::ProtocolError); });
        return;
    }
    // Registrado aqui, e não no executor, para que a fila dele não conte como atraso da rede.
    const Micros arrival = executor_.clock().now();
    post([this, arrival, message = std::move(message)] {
        --pendingInput_;
        if (state_ == SessionState::Closed) return;
        if (!message) {
            log::warn("sessão", "mensagem de controle inválida");
            close(Reason::ProtocolError);
            return;
        }
        markAlive();
        if (const auto* ping = std::get_if<msg::Ping>(&*message)) {
            sendFeedback(msg::Pong{ping->sent, static_cast<std::uint64_t>(arrival.count()),
                                   static_cast<std::uint64_t>(executor_.clock().now().count())});
        } else if (const auto* pong = std::get_if<msg::Pong>(&*message)) {
            const std::lock_guard lock(clockMutex_);
            clockSync_.add(Micros{static_cast<Micros::rep>(pong->sent)},
                           Micros{static_cast<Micros::rep>(pong->received)},
                           Micros{static_cast<Micros::rep>(pong->replied)}, arrival);
            metrics_.rttMs.add(toMillis(clockSync_.rtt()));
        } else {
            handle(*message);
        }
    });
}

void Session::handle(const msg::SessionMessage& message) {
    const bool presentsPeer = role_ == Role::Host
                                  ? std::holds_alternative<msg::DeviceCapabilities>(message)
                                  : std::holds_alternative<msg::HostCapabilities>(message);
    if (presentsPeer && !peerKnown_) {
        peerKnown_ = true;
        if (state_ == SessionState::Connecting) state_ = SessionState::Active;
        observer_.onSessionMessage(message);
        return;
    }
    if (const auto* bye = std::get_if<msg::Bye>(&message)) {
        finish(bye->reason);
        return;
    }
    // Nada além da apresentação e da despedida faz sentido antes de conhecer o par.
    if (!peerKnown_) {
        log::warn("sessão", "mensagem antes da apresentação do par");
        close(Reason::ProtocolError);
        return;
    }
    if (const auto* request = std::get_if<msg::FeatureRequest>(&message)) {
        features_.onMessage(*request);
    } else if (const auto* update = std::get_if<msg::FeatureUpdate>(&message)) {
        features_.onMessage(*update);
    } else {
        observer_.onSessionMessage(message);
    }
}

void Session::onTouch(BytesView data) {
    if (role_ != Role::Host || !features_.openEpoch(Feature::Touch)) return;
    if (++pendingInput_ > kMaxPendingInput) {
        post([this] { close(Reason::ProtocolError); });
        return;
    }
    post([this, copy = Bytes(data.begin(), data.end())] {
        --pendingInput_;
        // A porta é conferida de novo: pode ter fechado enquanto o evento esperava.
        if (state_ != SessionState::Active || !features_.openEpoch(Feature::Touch)) return;
        metrics_.of(StreamId::Touch).units++;
        observer_.onTouchData(copy);
    });
}

// Mídia de uma função desligada aqui é descartada, mesmo que o outro lado insista em mandar.
void Session::onMedia(Message&& message) {
    const auto feature = featureOf(message.stream);
    StreamMetrics& stream = metrics_.of(message.stream);
    if (!feature || producerOf(*feature) == role_ ||
        !gateAccepts(message.stream, message.generation)) {
        stream.dropped++;
        return;
    }
    const Micros now = executor_.clock().now();
    stream.units++;
    stream.bytes += message.payload.size();
    stream.unitRate.add(now);
    stream.byteRate.add(now, static_cast<double>(message.payload.size()));

    if (message.stream == StreamId::Screen || message.stream == StreamId::Camera) {
        VideoReception& state = reception(message.stream);
        const std::lock_guard lock(state.mutex);
        if (state.lastArrival > Micros{0}) stream.intervalMs.add(toMillis(now - state.lastArrival));
        state.lastArrival = now;
    }
    observer_.onMedia(std::move(message));
}

void Session::onKeyframeNeeded(StreamId stream) {
    observer_.onKeyframeNeeded(stream);
}

void Session::onTransportClosed(Reason reason) {
    post([this, reason] {
        transportOpen_ = false;
        finish(reason);
    });
}

void Session::markAlive() {
    lastHeard_ = executor_.clock().now();
    if (state_ != SessionState::Suspended) return;
    state_ = SessionState::Active;
    log::info("sessão", "par voltou a responder");
    observer_.onResumed();
}

void Session::suspend() {
    suspendedAt_ = executor_.clock().now();
    log::warn("sessão", "par sem responder; mídia interrompida");
    // Sem saber o que acontece do outro lado, nada é captado nem controlado. Quando o par voltar,
    // cada lado religa o que uma pessoa deixou marcado.
    features_.revokeSensitive(Reason::LinkLost);
    state_ = SessionState::Suspended;
    observer_.onSuspended();
}

void Session::tick() {
    tickTimer_ = executor_.postAfter(kTick, [this] { tick(); });
    const Micros now = executor_.clock().now();
    const Micros late = now - lastTick_ - kTick;
    lastTick_ = now;
    // Parado por mais tempo do que o par espera, como um aplicativo que o Android congelou: do lado
    // de lá a sessão já acabou, e insistir nela só adiaria a retomada.
    if (peerKnown_ && late > kSilenceLimit + kSuspendLimit) return close(Reason::LinkLost);
    // O tempo em que este lado ficou parado não é silêncio do outro: o que ele mandou pode estar na
    // fila, logo atrás deste aviso.
    if (late > kStall) lastHeard_ += late;

    if (ticks_++ % kTicksPerPing == 0) {
        sendFeedback(msg::Ping{static_cast<std::uint64_t>(now.count())});
    }
    switch (state_.load()) {
    case SessionState::Connecting:
        if (now - lastHeard_ > kHandshakeLimit) close(Reason::Timeout);
        break;
    case SessionState::Active:
        if (now - lastHeard_ > kSilenceLimit) {
            suspend();
        } else {
            sendReport(role_ == Role::Device ? StreamId::Screen : StreamId::Camera);
        }
        break;
    case SessionState::Suspended:
        if (now - suspendedAt_ > kSuspendLimit) close(Reason::LinkLost);
        break;
    case SessionState::Closed: break;
    }
}

// Leva totais, e não diferenças: um relatório perdido não esconde o que aconteceu antes dele.
void Session::sendReport(StreamId stream) {
    const auto feature = featureOf(stream);
    if (!feature || !features_.isOn(*feature)) return;
    const ReceiveCounters total = transport_->received(stream);
    const Micros now = executor_.clock().now();
    StreamMetrics& measured = metrics_.of(stream);
    measured.lost = total.lost;

    msg::ReceiverReport report;
    report.stream = stream;
    report.at = static_cast<std::uint64_t>(now.count());
    report.expected = total.expected;
    report.lost = total.lost;
    report.bytes = total.bytes;
    report.queueDelayUs = clampU32(static_cast<double>(total.queueDelay.count()));
    measured.queueMs.add(toMillis(total.queueDelay));
    {
        VideoReception& state = reception(stream);
        const std::lock_guard lock(state.mutex);
        report.latencyUs = clampU32(state.latencyUs);
    }
    sendFeedback(report);
}

} // namespace md
