// Sessão inteira sobre um único canal TLS: usada no cabo USB.
#pragma once

#include <array>
#include <atomic>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <thread>

#include "md/core/clock_sync.hpp"
#include "md/core/mux.hpp"
#include "md/core/transport.hpp"
#include "md/transport/event_gate.hpp"
#include "md/transport/secure_link.hpp"

namespace md {

class CableTransport final : public Transport {
  public:
    // `pending` são bytes da sessão que chegaram junto com a última mensagem de enlace.
    CableTransport(std::unique_ptr<SecureLink> link, Bytes pending);
    ~CableTransport() override;

    void start(TransportListener& listener) override;
    void close() override;
    bool sendControl(BytesView data) override;
    // O cabo não perde nada e os comandos já passam na frente, então a fila deles serve.
    bool sendFeedback(BytesView data) override { return sendControl(data); }
    bool sendTouch(BytesView data, bool droppable) override;
    bool sendMedia(Message&& message) override;
    void discard(StreamId stream) override;
    void setTargetBitrate(StreamId /*stream*/, std::uint32_t /*bps*/) override {}
    void setLinkLimit(StreamId /*stream*/, LinkLimit /*limit*/) override {}
    [[nodiscard]] Micros backlog(StreamId stream) const override;
    [[nodiscard]] SendStats takeSendStats(StreamId /*stream*/) override { return {}; }
    [[nodiscard]] ReceiveCounters received(StreamId stream) const override;
    [[nodiscard]] RouteKind route() const override { return RouteKind::Usb; }

  private:
    // Perda medida pelas lacunas de numeração: no cabo, só quem envia descarta.
    struct Counter {
        ReceiveCounters total;
        std::uint64_t arrived = 0;
        std::uint32_t last = 0;
    };

    bool enqueue(Message&& message, bool droppable);
    void readLoop();
    void writeLoop();
    void count(const Message& message);
    void dispatch(Message&& message);
    void fail(Reason reason);

    std::unique_ptr<SecureLink> link_;
    Bytes pending_;
    EventGate gate_;
    FrameDecoder decoder_;

    mutable std::mutex receiveMutex_;
    std::array<Counter, kStreamCount> counters_;
    QueueDelayEstimator queue_; // do único vídeo que chega a este lado

    mutable std::mutex mutex_;
    std::condition_variable wake_;
    SendScheduler scheduler_;
    bool sending_ = false; // um trecho já saiu da fila, mas ainda não do computador ou aparelho
    bool stopping_ = false;
    std::atomic<bool> failed_{false};
    std::thread reader_;
    std::thread writer_;
};

} // namespace md
