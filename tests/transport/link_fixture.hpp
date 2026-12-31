// Dois lados ligados por uma conexão dentro do próprio computador, para exercitar a negociação real.
#pragma once

#include <atomic>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <utility>

#include <gtest/gtest.h>

#include "md/transport/link.hpp"

namespace md::test {

inline std::pair<std::unique_ptr<ByteChannel>, std::unique_ptr<ByteChannel>> channelPair() {
    std::promise<std::unique_ptr<ByteChannel>> accepted;
    const auto listener = TcpListener::open(
        {"127.0.0.1", 0}, {}, [&](std::unique_ptr<ByteChannel> channel, const std::string&) {
            accepted.set_value(std::move(channel));
        });
    auto mine = SocketChannel::connect(listener->endpoint(), Micros{5'000'000});
    return {std::move(mine), accepted.get_future().get()};
}

// Conta os canais abertos. O cabo USB é de um dono por vez, nas duas pontas.
class CountedChannel final : public ByteChannel {
  public:
    CountedChannel(std::unique_ptr<ByteChannel> inner, std::shared_ptr<std::atomic<int>> open)
        : inner_(std::move(inner)), open_(std::move(open)) {
        ++*open_;
    }
    ~CountedChannel() override { --*open_; }
    std::size_t read(std::span<std::uint8_t> out) override { return inner_->read(out); }
    bool write(BytesView data) override { return inner_->write(data); }
    void setReadDeadline(std::optional<Micros> d) override { inner_->setReadDeadline(d); }
    void close() override { inner_->close(); }
    [[nodiscard]] bool closed() const override { return inner_->closed(); }

  private:
    const std::unique_ptr<ByteChannel> inner_;
    const std::shared_ptr<std::atomic<int>> open_;
};

// Pessoa simulada: responde às perguntas conforme o teste mandar.
class FakeAuthority final : public LinkAuthority {
  public:
    bool isTrusted(const Fingerprint& peer) override { return trusted.contains(peer); }
    void forgotten(const Fingerprint& peer) override { trusted.erase(peer); }
    bool trust(const Fingerprint& peer, const std::string& name) override {
        trusted.insert(peer);
        lastName = name;
        return true;
    }
    void askPairing(const std::string& name, const std::string& code,
                    std::function<void(bool)> answer) override {
        ++questions;
        lastName = name;
        {
            const std::lock_guard lock(mutex);
            lastCode = code;
        }
        if (reply) answer(*reply);
    }
    // Para olhar enquanto a negociação ainda corre; depois dela, lastCode basta.
    bool codeShown() {
        const std::lock_guard lock(mutex);
        return !lastCode.empty();
    }
    void dismissPairing() override { ++dismissed; }

    std::set<Fingerprint> trusted;
    std::optional<bool> reply = true;
    std::string lastName;
    std::string lastCode;
    int questions = 0;
    int dismissed = 0;

  private:
    std::mutex mutex;
};

// Um PC e um aparelho com identidades próprias.
class LinkTest : public testing::Test {
  protected:
    std::pair<Greeting, Greeting> connect(const ContactRequest& request) {
        auto [hostEnd, deviceEnd] = channelPair();
        auto future = std::async(std::launch::async, [&, end = std::move(hostEnd)]() mutable {
            return receiveDevice(std::move(end), host, "PC de teste", window, hostSide);
        });
        Greeting deviceResult = contactHost(std::move(deviceEnd), device, request, deviceSide);
        // Um aparelho recusado some; o PC não pode ficar esperando por ele.
        if (!deviceResult.link) deviceResult.link.reset();
        return {future.get(), std::move(deviceResult)};
    }

    ManualClock clock;
    Identity host = *Identity::create();
    Identity device = *Identity::create();
    PairingWindow window{clock};
    FakeAuthority hostSide;
    FakeAuthority deviceSide;
};

} // namespace md::test
