// TLS 1.3 mútuo: adulteração, impostor, estranho mudo e versões antigas.
#include <random>

#include <openssl/ssl.h>

#include "link_fixture.hpp"
#include "md/transport/secure_link.hpp"

using namespace md;
using namespace md::test;

namespace {

struct Links {
    std::unique_ptr<SecureLink> server;
    std::unique_ptr<SecureLink> client;
};

Links negotiate(const Identity& server, const Identity& client,
                SecureLink::Accept accept = nullptr) {
    auto [a, b] = channelPair();
    auto future = std::async(std::launch::async, [&, end = std::move(a)]() mutable {
        return SecureLink::negotiate(std::move(end), server, SecureLink::Side::Server,
                                     Micros{2'000'000});
    });
    Links links;
    links.client = SecureLink::negotiate(std::move(b), client, SecureLink::Side::Client,
                                         Micros{2'000'000}, std::move(accept));
    links.server = future.get();
    return links;
}

// Altera um byte dos dados cifrados que passam por ele.
class TamperingChannel final : public ByteChannel {
  public:
    explicit TamperingChannel(std::unique_ptr<ByteChannel> inner) : inner_(std::move(inner)) {}
    std::size_t read(std::span<std::uint8_t> out) override { return inner_->read(out); }
    bool write(BytesView data) override {
        Bytes copy(data.begin(), data.end());
        if (active && !copy.empty()) copy[copy.size() / 2] ^= 1U;
        return inner_->write(copy);
    }
    void setReadDeadline(std::optional<Micros> d) override { inner_->setReadDeadline(d); }
    void close() override { inner_->close(); }
    bool closed() const override { return inner_->closed(); }
    std::atomic<bool> active{false};

  private:
    std::unique_ptr<ByteChannel> inner_;
};

} // namespace

TEST(SecureLink, CadaLadoConheceOOutroEOsSegredosCoincidem) {
    const Identity a = *Identity::create();
    const Identity b = *Identity::create();
    const Links links = negotiate(a, b);
    ASSERT_TRUE(links.server && links.client);
    EXPECT_EQ(links.client->peer(), a.fingerprint());
    EXPECT_EQ(links.server->peer(), b.fingerprint());
    EXPECT_EQ(links.server->exportSecret("x", 32), links.client->exportSecret("x", 32));
    EXPECT_EQ(links.server->exportSecret("x", 32).size(), 32U);
}

TEST(SecureLink, TrafegoIntensoNosDoisSentidosChegaIntacto) {
    const Identity a = *Identity::create();
    const Identity b = *Identity::create();
    const Links links = negotiate(a, b);
    ASSERT_TRUE(links.server && links.client);
    constexpr std::size_t kTotal = 20'000'000;
    const auto send = [](SecureLink& link) {
        std::uint32_t state = 7;
        Bytes chunk;
        for (std::size_t sent = 0; sent < kTotal; sent += chunk.size()) {
            chunk.resize(std::min<std::size_t>(1 + state % 40'000, kTotal - sent));
            for (auto& byte : chunk)
                byte = static_cast<std::uint8_t>((state = state * 1664525 + 1013904223) >> 24U);
            ASSERT_TRUE(link.write(chunk));
        }
    };
    const auto receive = [](SecureLink& link) {
        std::uint32_t state = 7;
        Bytes chunk(16'384);
        std::size_t total = 0;
        std::size_t left = 0;
        while (total < kTotal) {
            const std::size_t size = link.read(chunk);
            ASSERT_GT(size, 0U);
            for (std::size_t i = 0; i < size; ++i) {
                if (left == 0) left = std::min<std::size_t>(1 + state % 40'000, kTotal - total - i);
                ASSERT_EQ(chunk[i],
                          static_cast<std::uint8_t>((state = state * 1664525 + 1013904223) >> 24U));
                --left;
            }
            total += size;
        }
    };
    std::thread s1([&] { send(*links.server); });
    std::thread s2([&] { send(*links.client); });
    std::thread r1([&] { receive(*links.server); });
    receive(*links.client);
    s1.join();
    s2.join();
    r1.join();
}

TEST(SecureLink, ImpostorERecusadoAntesDeVerNossoCertificado) {
    const Identity expected = *Identity::create();
    const Identity impostor = *Identity::create();
    const Links links = negotiate(impostor, *Identity::create(), [&](const Fingerprint& peer) {
        return peer == expected.fingerprint();
    });
    EXPECT_FALSE(links.client);
    EXPECT_FALSE(links.server);
}

TEST(SecureLink, DadosAdulteradosEncerramAConexao) {
    auto [a, b] = channelPair();
    auto tampering = std::make_unique<TamperingChannel>(std::move(a));
    TamperingChannel& control = *tampering;
    const Identity server = *Identity::create();
    auto future = std::async(std::launch::async, [&, end = std::move(tampering)]() mutable {
        return SecureLink::negotiate(std::move(end), server, SecureLink::Side::Server,
                                     Micros{2'000'000});
    });
    const auto client = SecureLink::negotiate(std::move(b), *Identity::create(),
                                              SecureLink::Side::Client, Micros{2'000'000});
    const auto link = future.get();
    ASSERT_TRUE(client && link);
    control.active = true;
    ASSERT_TRUE(link->write(Bytes(100, 1)));
    Bytes out(200);
    EXPECT_EQ(client->read(out), 0U);
    EXPECT_TRUE(client->closed());
}

TEST(SecureLink, EstranhoMudoNaoPrendeOServidor) {
    auto [a, b] = channelPair();
    const auto before = SteadyClock::instance().now();
    EXPECT_FALSE(SecureLink::negotiate(std::move(a), *Identity::create(), SecureLink::Side::Server,
                                       Micros{300'000}));
    EXPECT_LT(SteadyClock::instance().now() - before, Micros{1'500'000});
}

TEST(SecureLink, ClienteSemCertificadoOuComTlsAntigoERecusado) {
    for (const bool oldTls : {true, false}) {
        auto [a, b] = channelPair();
        auto future = std::async(std::launch::async, [end = std::move(a)]() mutable {
            return SecureLink::negotiate(std::move(end), *Identity::create(),
                                         SecureLink::Side::Server, Micros{1'000'000});
        });
        SSL_CTX* context = SSL_CTX_new(TLS_method());
        if (oldTls) SSL_CTX_set_max_proto_version(context, TLS1_2_VERSION);
        constexpr unsigned char alpn[] = "\x0emultidisplay/1";
        SSL_CTX_set_alpn_protos(context, alpn, sizeof alpn - 1);
        SSL* ssl = SSL_new(context);
        BIO* in = BIO_new(BIO_s_mem());
        BIO* out = BIO_new(BIO_s_mem());
        SSL_set_bio(ssl, in, out);
        SSL_set_connect_state(ssl);
        Bytes buffer(20'000);
        b->setReadDeadline(SteadyClock::instance().now() + Micros{1'000'000});
        for (int i = 0; i < 6; ++i) {
            SSL_do_handshake(ssl);
            const int pending = BIO_read(out, buffer.data(), static_cast<int>(buffer.size()));
            if (pending > 0) b->write(BytesView(buffer).first(static_cast<std::size_t>(pending)));
            const std::size_t size = b->read(buffer);
            if (size == 0) break;
            BIO_write(in, buffer.data(), static_cast<int>(size));
        }
        EXPECT_FALSE(future.get());
        SSL_free(ssl);
        SSL_CTX_free(context);
    }
}
