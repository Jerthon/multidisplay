// Duas threads no mesmo canal: uma lê e entrega, a outra escreve na ordem de prioridade.
#include "md/transport/cable_transport.hpp"

#include <utility>

#include "md/core/log.hpp"

namespace md {
namespace {

// Até este tamanho, mensagens pequenas seguem na mesma escrita.
constexpr std::size_t kCoalesce = 4096;

} // namespace

CableTransport::CableTransport(std::unique_ptr<SecureLink> link, Bytes pending)
    : link_(std::move(link)), pending_(std::move(pending)), scheduler_(SteadyClock::instance()) {}

CableTransport::~CableTransport() {
    close();
}

void CableTransport::start(TransportListener& listener) {
    gate_.open(listener);
    link_->setReadDeadline(std::nullopt);
    reader_ = std::thread([this] { readLoop(); });
    writer_ = std::thread([this] { writeLoop(); });
}

void CableTransport::close() {
    {
        const std::lock_guard lock(mutex_);
        stopping_ = true;
    }
    wake_.notify_all();
    // A despedida enfileirada logo antes merece uma chance de sair: sem ela, o outro lado trataria
    // o fim como uma queda e tentaria voltar. O canal parado não merece mais do que isso.
    if (writer_.joinable()) {
        std::unique_lock lock(mutex_);
        wake_.wait_for(lock, Millis{200},
                       [this] { return (scheduler_.empty() && !sending_) || failed_; });
    }
    link_->close();
    gate_.close();
    if (reader_.joinable()) reader_.join();
    if (writer_.joinable()) writer_.join();
}

// Comando ou toque sem lugar na fila: o outro lado parou de ler, e isso é queda, não atraso.
bool CableTransport::enqueue(Message&& message, bool droppable) {
    const StreamId stream = message.stream;
    SendScheduler::Result result{};
    {
        const std::lock_guard lock(mutex_);
        if (stopping_ || failed_) return false;
        result = scheduler_.enqueue(std::move(message), droppable);
    }
    wake_.notify_all();
    switch (result) {
    case SendScheduler::Result::Queued: return true;
    case SendScheduler::Result::Dropped: return false;
    case SendScheduler::Result::NeedKeyframe:
        gate_.deliver([&](TransportListener& listener) { listener.onKeyframeNeeded(stream); });
        return false;
    case SendScheduler::Result::Overflow:
        log::warn("cabo", "o outro lado parou de receber");
        fail(Reason::LinkLost);
        return false;
    }
    return false;
}

bool CableTransport::sendControl(BytesView data) {
    Message message;
    message.stream = StreamId::Control;
    message.payload.assign(data.begin(), data.end());
    return enqueue(std::move(message), false);
}

bool CableTransport::sendTouch(BytesView data, bool droppable) {
    Message message;
    message.stream = StreamId::Touch;
    message.payload.assign(data.begin(), data.end());
    return enqueue(std::move(message), droppable);
}

bool CableTransport::sendMedia(Message&& message) {
    return enqueue(std::move(message), false);
}

void CableTransport::discard(StreamId stream) {
    const std::lock_guard lock(mutex_);
    scheduler_.discard(stream);
}

Micros CableTransport::backlog(StreamId stream) const {
    const std::lock_guard lock(mutex_);
    return scheduler_.backlog(stream);
}

ReceiveCounters CableTransport::received(StreamId stream) const {
    const std::lock_guard lock(receiveMutex_);
    ReceiveCounters total = counters_[index(stream)].total;
    total.queueDelay = queue_.current(SteadyClock::instance().now());
    return total;
}

void CableTransport::fail(Reason reason) {
    if (failed_.exchange(true)) return;
    link_->close();
    wake_.notify_all();
    gate_.deliver([&](TransportListener& listener) { listener.onTransportClosed(reason); });
}

// O cabo não perde nada. Uma lacuna na numeração é descarte de quem enviou, e a qualidade precisa
// reagir a ela como a uma perda.
void CableTransport::count(const Message& message) {
    const std::lock_guard lock(receiveMutex_);
    Counter& counter = counters_[index(message.stream)];
    counter.total.expected += counter.arrived == 0 ? 1 : message.sequence - counter.last;
    ++counter.arrived;
    counter.last = message.sequence;
    counter.total.bytes += message.payload.size();
    counter.total.lost =
        counter.total.expected > counter.arrived ? counter.total.expected - counter.arrived : 0;
    if (message.stream == StreamId::Screen || message.stream == StreamId::Camera) {
        queue_.add(Micros{static_cast<Micros::rep>(message.captureUs)},
                   SteadyClock::instance().now());
    }
}

void CableTransport::dispatch(Message&& message) {
    count(message);
    gate_.deliver([&](TransportListener& listener) {
        switch (message.stream) {
        case StreamId::Control: listener.onControl(message.payload); break;
        case StreamId::Touch: listener.onTouch(message.payload); break;
        default: listener.onMedia(std::move(message));
        }
    });
}

// `pending_` traz o que chegou colado ao fim da apresentação e já pertence à sessão.
void CableTransport::readLoop() {
    gate_.deliver([](TransportListener& listener) { listener.onTransportReady(); });
    const auto handler = [this](Message&& message) { dispatch(std::move(message)); };
    bool valid = decoder_.feed(pending_, handler);
    pending_ = {};
    Bytes chunk(mux::kMaxFragment + mux::kHeaderSize);
    while (valid) {
        const std::size_t size = link_->read(chunk);
        if (size == 0) return fail(Reason::LinkLost);
        valid = decoder_.feed(BytesView(chunk).first(size), handler);
    }
    log::warn("cabo", "dados fora do protocolo; conexão encerrada");
    fail(Reason::ProtocolError);
}

void CableTransport::writeLoop() {
    Bytes fragment;
    while (true) {
        {
            std::unique_lock lock(mutex_);
            wake_.wait(lock, [this] { return stopping_ || failed_ || !scheduler_.empty(); });
            fragment.clear();
            // Mensagens pequenas viajam juntas: cada escrita custa um registro TLS e uma
            // transferência USB.
            while (!failed_ && fragment.size() < kCoalesce && scheduler_.next(fragment)) {
            }
            // O laço continua durante o encerramento até esvaziar a fila ou o canal fechar.
            if (fragment.empty()) {
                if (stopping_ || failed_) return;
                continue;
            }
            sending_ = true;
        }
        const bool written = link_->write(fragment);
        {
            const std::lock_guard lock(mutex_);
            sending_ = false;
        }
        // close() espera por esta notificação para saber que tudo saiu.
        wake_.notify_all();
        if (!written) return fail(Reason::LinkLost);
    }
}

} // namespace md
