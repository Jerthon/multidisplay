// O canal USB do Android usa só chamadas POSIX. Aqui um soquete de pacotes faz o papel do driver:
// como ele, entrega um pacote por leitura e não acorda quando outra thread fecha o descritor.
#include <array>
#include <chrono>
#include <csignal>
#include <future>
#include <random>
#include <thread>

#include <gtest/gtest.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include "accessory_channel.hpp"
#include "md/transport/secure_link.hpp"
#include "md/usb/accessory.hpp"

using namespace md;
using namespace md::android;
using namespace std::chrono_literals;

namespace {

// Um cabo simulado: a ponta do aparelho vai para o canal, a do computador fica com o teste.
class Cable {
  public:
    Cable() {
        // No Android o descritor não é um soquete e nunca gera SIGPIPE.
        std::signal(SIGPIPE, SIG_IGN);
        EXPECT_EQ(::socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, ends_.data()), 0);
    }
    ~Cable() { unplug(); }
    Cable(const Cable&) = delete;
    Cable& operator=(const Cable&) = delete;

    [[nodiscard]] int device() const { return ends_[0]; }
    [[nodiscard]] int host() const { return ends_[1]; }
    void unplug() {
        if (ends_[1] >= 0) ::close(std::exchange(ends_[1], -1));
    }
    // Entrega ao teste a posse da ponta do computador.
    [[nodiscard]] int takeHost() { return std::exchange(ends_[1], -1); }

  private:
    std::array<int, 2> ends_{-1, -1};
};

// Lado do computador sobre a outra ponta, com as mesmas regras da libusb.
class SocketPort final : public UsbPort {
  public:
    explicit SocketPort(int descriptor) : descriptor_(descriptor) {}
    ~SocketPort() override { ::close(descriptor_); }
    int controlIn(std::uint8_t, std::span<std::uint8_t>) override { return kGone; }
    int controlOut(std::uint8_t, std::uint16_t, BytesView) override { return kGone; }
    int bulkIn(std::span<std::uint8_t> data, Millis timeout) override {
        pollfd ready{descriptor_, POLLIN, 0};
        if (::poll(&ready, 1, static_cast<int>(timeout.count())) == 0) return kTimeout;
        const ssize_t size = ::read(descriptor_, data.data(), data.size());
        return size > 0 ? static_cast<int>(size) : kGone;
    }
    int bulkOut(BytesView data, Millis timeout) override {
        pollfd ready{descriptor_, POLLOUT, 0};
        if (::poll(&ready, 1, static_cast<int>(timeout.count())) == 0) return kTimeout;
        const ssize_t size = ::write(descriptor_, data.data(), data.size());
        return size > 0 ? static_cast<int>(size) : kGone;
    }
    [[nodiscard]] std::size_t maxPacket() const override { return 512; }

  private:
    const int descriptor_;
};

Bytes sequence(std::size_t size) {
    Bytes data(size);
    for (std::size_t i = 0; i < size; ++i) data[i] = static_cast<std::uint8_t>(i * 7);
    return data;
}

} // namespace

TEST(AccessoryChannel, NenhumaEscritaTerminaEmPacoteCheio) {
    for (const std::size_t size : {1UL, 511UL, 512UL, 1'024UL, 16'384UL, 40'000UL}) {
        Cable cable;
        AccessoryChannel channel(cable.device());
        const Bytes data = sequence(size);
        ASSERT_TRUE(channel.write(data));
        Bytes received;
        Bytes packet(AccessoryChannel::kTransfer);
        while (received.size() < size) {
            const ssize_t part = ::read(cable.host(), packet.data(), packet.size());
            ASSERT_GT(part, 0);
            EXPECT_NE(part % 512, 0) << size;
            received.insert(received.end(), packet.begin(), packet.begin() + part);
        }
        EXPECT_EQ(received, data);
    }
}

TEST(AccessoryChannel, LeituraPreservaSobrasEPrazo) {
    Cable cable;
    AccessoryChannel channel(cable.device());
    const Bytes sent = sequence(100);
    ASSERT_EQ(::write(cable.host(), sent.data(), sent.size()), 100);
    Bytes out(60);
    EXPECT_EQ(channel.read(out), 60U);
    EXPECT_EQ(channel.read(out), 40U);
    EXPECT_EQ(out[0], static_cast<std::uint8_t>(60 * 7));
    channel.setReadDeadline(SteadyClock::instance().now() + Micros{20'000});
    EXPECT_EQ(channel.read(out), 0U);
    EXPECT_FALSE(channel.closed());
}

TEST(AccessoryChannel, EncerrarLiberaQuemEstaLendo) {
    Cable cable;
    AccessoryChannel channel(cable.device());
    auto reading = std::async(std::launch::async, [&] {
        Bytes out(10);
        return channel.read(out);
    });
    EXPECT_EQ(reading.wait_for(50ms), std::future_status::timeout);
    channel.close();
    ASSERT_EQ(reading.wait_for(2s), std::future_status::ready);
    EXPECT_EQ(reading.get(), 0U);
}

TEST(AccessoryChannel, EncerrarLiberaQuemEstaEscrevendo) {
    Cable cable;
    AccessoryChannel channel(cable.device());
    // Ninguém lê do outro lado: em algum momento a escrita fica presa no sistema.
    auto writing = std::async(std::launch::async, [&] {
        const Bytes data(100'000);
        while (channel.write(data)) {
        }
    });
    EXPECT_EQ(writing.wait_for(200ms), std::future_status::timeout);
    channel.close();
    EXPECT_EQ(writing.wait_for(2s), std::future_status::ready);
}

TEST(AccessoryChannel, CaboRetiradoEncerraOsDoisSentidos) {
    Cable cable;
    AccessoryChannel channel(cable.device());
    cable.unplug();
    Bytes out(10);
    EXPECT_EQ(channel.read(out), 0U);
    EXPECT_TRUE(channel.closed());
    EXPECT_FALSE(channel.write(out));
}

TEST(AccessoryChannel, NasceEMorreSemEsperas) {
    // O sinal que libera a leitura pode chegar antes dela; a destruição precisa insistir.
    const auto start = std::chrono::steady_clock::now();
    for (int i = 0; i < 50; ++i) {
        Cable cable;
        const AccessoryChannel channel(cable.device());
    }
    EXPECT_LT(std::chrono::steady_clock::now() - start, 5s);
}

TEST(AccessoryChannel, TlsEntreAparelhoEComputadorPeloCaboSimulado) {
    Cable cable;
    const Identity host = *Identity::create();
    const Identity device = *Identity::create();
    auto future = std::async(std::launch::async, [&, end = cable.takeHost()] {
        return SecureLink::negotiate(
            std::make_unique<UsbChannel>(std::make_unique<SocketPort>(end)), host,
            SecureLink::Side::Server, Micros{5'000'000});
    });
    const auto phone = SecureLink::negotiate(std::make_unique<AccessoryChannel>(cable.device()),
                                             device, SecureLink::Side::Client, Micros{5'000'000});
    const auto computer = future.get();
    ASSERT_TRUE(phone && computer);
    EXPECT_EQ(phone->peer(), host.fingerprint());
    EXPECT_EQ(computer->peer(), device.fingerprint());

    // Vídeo em um sentido e voz no outro, ao mesmo tempo, em tamanhos que cruzam os limites do USB.
    constexpr std::size_t kTotal = 4'000'000;
    const auto send = [](SecureLink& link) {
        const Bytes data = sequence(kTotal);
        for (std::size_t sent = 0, i = 0; sent < kTotal; ++i) {
            const std::size_t size = std::min<std::size_t>(1 + i * 509 % 40'000, kTotal - sent);
            if (!link.write(BytesView(data).subspan(sent, size))) return;
            sent += size;
        }
    };
    const auto receive = [](SecureLink& link) {
        Bytes received;
        Bytes chunk(16'384);
        while (received.size() < kTotal) {
            const std::size_t size = link.read(chunk);
            if (size == 0) break;
            received.insert(received.end(), chunk.begin(),
                            chunk.begin() + static_cast<std::ptrdiff_t>(size));
        }
        return received;
    };
    std::jthread down([&] { send(*computer); });
    std::jthread up([&] { send(*phone); });
    auto fromPhone = std::async(std::launch::async, [&] { return receive(*computer); });
    const Bytes expected = sequence(kTotal);
    EXPECT_EQ(receive(*phone), expected);
    EXPECT_EQ(fromPhone.get(), expected);
}
