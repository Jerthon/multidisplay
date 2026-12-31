// Par de transportes ligados em memória, com atraso e corte controlados pelo teste.
#pragma once

#include <memory>
#include <utility>

#include "md/core/executor.hpp"
#include "md/core/transport.hpp"

namespace md::test {

// Condições compartilhadas pelas duas pontas.
struct FakeLink {
    Micros latency{1'000};
    bool cut = false;          // engole tudo em silêncio, como um cabo com mau contato
    bool controlStuck = false; // só os comandos param, à espera de uma retransmissão
    int feedbackEvery = 1;     // de cada tantos sinais, um chega
};

class FakeTransport final : public Transport {
  public:
    FakeTransport(ManualExecutor& executor, std::shared_ptr<FakeLink> link)
        : executor_(executor), link_(std::move(link)) {}
    ~FakeTransport() override { *alive_ = false; }

    static std::pair<std::unique_ptr<FakeTransport>, std::unique_ptr<FakeTransport>>
    makePair(ManualExecutor& executor, const std::shared_ptr<FakeLink>& link) {
        auto a = std::make_unique<FakeTransport>(executor, link);
        auto b = std::make_unique<FakeTransport>(executor, link);
        a->peer_ = b.get();
        a->peerAlive_ = b->alive_;
        b->peer_ = a.get();
        b->peerAlive_ = a->alive_;
        return {std::move(a), std::move(b)};
    }

    void start(TransportListener& listener) override {
        listener_ = &listener;
        executor_.post([this, alive = alive_] {
            if (*alive && listener_ != nullptr) listener_->onTransportReady();
        });
    }
    void close() override {
        listener_ = nullptr;
        deliver([](TransportListener& peer) { peer.onTransportClosed(Reason::LinkLost); });
        peer_ = nullptr;
    }
    bool sendControl(BytesView data) override {
        if (link_->controlStuck) return true;
        return deliver([copy = Bytes(data.begin(), data.end())](TransportListener& peer) {
            peer.onControl(copy);
        });
    }
    bool sendFeedback(BytesView data) override {
        if (++feedbackSent % link_->feedbackEvery != 0) return true;
        return deliver([copy = Bytes(data.begin(), data.end())](TransportListener& peer) {
            peer.onFeedback(copy);
        });
    }
    bool sendTouch(BytesView data, bool /*droppable*/) override {
        return deliver([copy = Bytes(data.begin(), data.end())](TransportListener& peer) {
            peer.onTouch(copy);
        });
    }
    bool sendMedia(Message&& message) override {
        ++mediaSent;
        return deliver([message = std::move(message)](TransportListener& peer) {
            Message copy = message;
            peer.onMedia(std::move(copy));
        });
    }
    void discard(StreamId stream) override { discarded.push_back(stream); }
    void setTargetBitrate(StreamId /*stream*/, std::uint32_t /*bps*/) override {}
    void setLinkLimit(StreamId /*stream*/, LinkLimit /*limit*/) override {}
    [[nodiscard]] Micros backlog(StreamId /*stream*/) const override { return Micros{0}; }
    [[nodiscard]] SendStats takeSendStats(StreamId /*stream*/) override { return {}; }
    [[nodiscard]] ReceiveCounters received(StreamId /*stream*/) const override { return {}; }
    [[nodiscard]] RouteKind route() const override { return RouteKind::Usb; }

    int mediaSent = 0;
    int feedbackSent = 0;
    std::vector<StreamId> discarded;

  private:
    template <class F>
    bool deliver(F action) {
        if (peer_ == nullptr || link_->cut) return false;
        executor_.postAfter(link_->latency, [peer = peer_, alive = peerAlive_, link = link_,
                                             action = std::move(action)] {
            if (*alive && !link->cut && peer->listener_ != nullptr) action(*peer->listener_);
        });
        return true;
    }

    ManualExecutor& executor_;
    std::shared_ptr<FakeLink> link_;
    TransportListener* listener_ = nullptr;
    FakeTransport* peer_ = nullptr;
    std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
    std::shared_ptr<bool> peerAlive_;
};

} // namespace md::test
