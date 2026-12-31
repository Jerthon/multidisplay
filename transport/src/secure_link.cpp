#include "md/transport/secure_link.hpp"

#include <array>
#include <utility>

#include <openssl/err.h>
#include <openssl/ssl.h>

#include "md/core/log.hpp"

namespace md {
namespace {

// Comprimento seguido do nome, no formato do ALPN. Impede confundir o serviço com outro.
constexpr std::array<unsigned char, 15> kAlpn{14,  'm', 'u', 'l', 't', 'i', 'd', 'i',
                                              's', 'p', 'l', 'a', 'y', '/', '1'};
constexpr std::size_t kReadSize = 16 * 1024 + 512;
// Troca a chave muito antes do limite do AES-GCM (cerca de 24 milhões de registros).
constexpr std::uint64_t kRekeyInterval = 4'000'000;
// Um certificado nosso tem cerca de 400 bytes; o padrão do OpenSSL aceitaria 100 KB de estranhos.
constexpr long kMaxCertificateList = 8L * 1024;

int selectAlpn(SSL* /*ssl*/, const unsigned char** out, unsigned char* outSize,
               const unsigned char* offered, unsigned int offeredSize, void* /*context*/) {
    unsigned char* chosen = nullptr;
    if (SSL_select_next_proto(&chosen, outSize, kAlpn.data(), kAlpn.size(), offered, offeredSize) !=
        OPENSSL_NPN_NEGOTIATED) {
        return SSL_TLSEXT_ERR_ALERT_FATAL;
    }
    *out = chosen;
    return SSL_TLSEXT_ERR_OK;
}

// Substitui a validação por cadeia. A posse da chave privada continua sendo provada pelo TLS.
int verifyPeer(X509_STORE_CTX* store, void* context) {
    X509* certificate = X509_STORE_CTX_get0_cert(store);
    if (certificate == nullptr) return 0;
    const auto& accept = *static_cast<const SecureLink::Accept*>(context);
    return !accept || accept(fingerprintOf(certificate)) ? 1 : 0;
}

using ContextPtr = std::unique_ptr<SSL_CTX, decltype(&SSL_CTX_free)>;

ContextPtr makeContext(const Identity& identity, SecureLink::Accept& accept) {
    ContextPtr context(SSL_CTX_new(TLS_method()), SSL_CTX_free);
    if (!context) return context;
    SSL_CTX* raw = context.get();
    SSL_CTX_set_min_proto_version(raw, TLS1_3_VERSION);
    SSL_CTX_set_max_proto_version(raw, TLS1_3_VERSION);
    SSL_CTX_set_ciphersuites(raw, "TLS_AES_128_GCM_SHA256:TLS_CHACHA20_POLY1305_SHA256");
    SSL_CTX_set1_sigalgs_list(raw, "ECDSA+SHA256");
    // Cada conexão prova a identidade de novo: sem retomada, a revogação vale imediatamente.
    SSL_CTX_set_options(raw, SSL_OP_NO_TICKET);
    SSL_CTX_set_num_tickets(raw, 0);
    SSL_CTX_set_session_cache_mode(raw, SSL_SESS_CACHE_OFF);
    SSL_CTX_set_max_cert_list(raw, kMaxCertificateList);
    SSL_CTX_set_verify(raw, SSL_VERIFY_PEER | SSL_VERIFY_FAIL_IF_NO_PEER_CERT, nullptr);
    SSL_CTX_set_cert_verify_callback(raw, verifyPeer, &accept);
    SSL_CTX_set_alpn_select_cb(raw, selectAlpn, nullptr);
    SSL_CTX_set_alpn_protos(raw, kAlpn.data(), kAlpn.size());
    if (SSL_CTX_use_certificate(raw, identity.certificate()) != 1 ||
        SSL_CTX_use_PrivateKey(raw, identity.key()) != 1) {
        context.reset();
    }
    return context;
}

} // namespace

SecureLink::SecureLink(std::unique_ptr<ByteChannel> channel)
    : channel_(std::move(channel)), readBuffer_(kReadSize) {}

SecureLink::~SecureLink() {
    channel_->close();
}

std::unique_ptr<SecureLink> SecureLink::negotiate(std::unique_ptr<ByteChannel> channel,
                                                  const Identity& identity, Side side,
                                                  Micros timeout, Accept accept) {
    std::unique_ptr<SecureLink> link(new SecureLink(std::move(channel)));
    link->accept_ = std::move(accept);
    link->setReadDeadline(SteadyClock::instance().now() + timeout);
    const bool completed = link->handshake(identity, side);
    ERR_clear_error();
    if (!completed) return nullptr;
    link->setReadDeadline(std::nullopt);
    return link;
}

bool SecureLink::handshake(const Identity& identity, Side side) {
    const ContextPtr context = makeContext(identity, accept_);
    if (!context) return false;
    ssl_ = std::shared_ptr<SSL>(SSL_new(context.get()), SSL_free);
    incoming_ = BIO_new(BIO_s_mem());
    outgoing_ = BIO_new(BIO_s_mem());
    SSL_set_bio(ssl_.get(), incoming_, outgoing_);
    side == Side::Server ? SSL_set_accept_state(ssl_.get()) : SSL_set_connect_state(ssl_.get());

    while (true) {
        const int result = SSL_do_handshake(ssl_.get());
        const int error = SSL_get_error(ssl_.get(), result);
        // Envia inclusive o alerta de recusa, para o outro lado não esperar o prazo inteiro.
        const bool sent = flush();
        if (result == 1 && sent) break;
        if (error != SSL_ERROR_WANT_READ || !sent) return false;
        const std::size_t size = channel_->read(readBuffer_);
        if (size == 0) return false;
        BIO_write(incoming_, readBuffer_.data(), static_cast<int>(size));
    }

    const unsigned char* protocol = nullptr;
    unsigned int protocolSize = 0;
    SSL_get0_alpn_selected(ssl_.get(), &protocol, &protocolSize);
    X509* certificate = SSL_get0_peer_certificate(ssl_.get());
    if (protocolSize != kAlpn.size() - 1 || certificate == nullptr) return false;
    peer_ = fingerprintOf(certificate);
    return true;
}

bool SecureLink::flush() {
    writeBuffer_.resize(BIO_ctrl_pending(outgoing_));
    if (writeBuffer_.empty()) return true;
    BIO_read(outgoing_, writeBuffer_.data(), static_cast<int>(writeBuffer_.size()));
    return channel_->write(writeBuffer_);
}

std::size_t SecureLink::read(std::span<std::uint8_t> out) {
    while (true) {
        {
            const std::lock_guard lock(tlsMutex_);
            const int size = SSL_read(ssl_.get(), out.data(), static_cast<int>(out.size()));
            if (size > 0) return static_cast<std::size_t>(size);
            if (SSL_get_error(ssl_.get(), size) != SSL_ERROR_WANT_READ) {
                // Registro adulterado ou encerramento: não há como continuar com segurança.
                ERR_clear_error();
                channel_->close();
                return 0;
            }
        }
        const std::size_t received = channel_->read(readBuffer_);
        if (received == 0) return 0;
        const std::lock_guard lock(tlsMutex_);
        BIO_write(incoming_, readBuffer_.data(), static_cast<int>(received));
    }
}

bool SecureLink::write(BytesView data) {
    const std::lock_guard order(writeMutex_);
    {
        const std::lock_guard lock(tlsMutex_);
        if (++written_ % kRekeyInterval == 0) {
            SSL_key_update(ssl_.get(), SSL_KEY_UPDATE_NOT_REQUESTED);
        }
        while (!data.empty()) {
            const int size = SSL_write(ssl_.get(), data.data(), static_cast<int>(data.size()));
            if (size <= 0) {
                ERR_clear_error();
                return false;
            }
            data = data.subspan(static_cast<std::size_t>(size));
        }
        writeBuffer_.resize(BIO_ctrl_pending(outgoing_));
        BIO_read(outgoing_, writeBuffer_.data(), static_cast<int>(writeBuffer_.size()));
    }
    // Fora da trava do TLS: um canal congestionado não pode impedir a leitura.
    return channel_->write(writeBuffer_);
}

Bytes SecureLink::exportSecret(std::string_view label, std::size_t size) const {
    Bytes secret(size);
    const std::lock_guard lock(tlsMutex_);
    if (SSL_export_keying_material(ssl_.get(), secret.data(), size, label.data(), label.size(),
                                   nullptr, 0, 0) != 1) {
        secret.clear();
    }
    return secret;
}

} // namespace md
