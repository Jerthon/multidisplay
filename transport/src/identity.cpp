#include "md/transport/identity.hpp"

#include <algorithm>
#include <utility>

#include <openssl/crypto.h>
#include <openssl/ec.h>
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/rand.h>
#include <openssl/x509.h>

namespace md {
namespace {

// O prazo não protege nada aqui, pois a confiança é revogada pela lista de pares. O valor longo
// evita que o produto pare de funcionar em uma data qualquer.
constexpr long kValiditySeconds = 60L * 60 * 24 * 365 * 30;

int hexValue(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

using BioPtr = std::unique_ptr<BIO, decltype(&BIO_free)>;

} // namespace

std::string toHex(BytesView data) {
    constexpr std::string_view digits = "0123456789abcdef";
    std::string text;
    text.reserve(data.size() * 2);
    for (const std::uint8_t byte : data) {
        text += digits[byte >> 4U];
        text += digits[byte & 0x0FU];
    }
    return text;
}

std::optional<Bytes> fromHex(std::string_view text) {
    if (text.size() % 2 != 0) return std::nullopt;
    Bytes data;
    data.reserve(text.size() / 2);
    for (std::size_t i = 0; i < text.size(); i += 2) {
        const int high = hexValue(text[i]);
        const int low = hexValue(text[i + 1]);
        if (high < 0 || low < 0) return std::nullopt;
        data.push_back(static_cast<std::uint8_t>(high * 16 + low));
    }
    return data;
}

std::optional<Fingerprint> fingerprintFromHex(std::string_view text) {
    const auto data = fromHex(text);
    Fingerprint fingerprint{};
    if (!data || data->size() != fingerprint.size()) return std::nullopt;
    std::ranges::copy(*data, fingerprint.begin());
    return fingerprint;
}

Bytes randomBytes(std::size_t size) {
    Bytes data(size);
    // Sem uma fonte aleatória confiável, continuar criaria chaves previsíveis.
    if (RAND_bytes(data.data(), static_cast<int>(size)) != 1) std::abort();
    return data;
}

std::array<std::uint8_t, 32> sha256(BytesView data) {
    std::array<std::uint8_t, 32> digest{};
    EVP_Digest(data.data(), data.size(), digest.data(), nullptr, EVP_sha256(), nullptr);
    return digest;
}

bool equalSecrets(BytesView a, BytesView b) {
    return a.size() == b.size() && CRYPTO_memcmp(a.data(), b.data(), a.size()) == 0;
}

void wipe(std::string& secret) {
    OPENSSL_cleanse(secret.data(), secret.size());
    secret.clear();
}

Fingerprint fingerprintOf(X509* certificate) {
    Fingerprint fingerprint{};
    X509_digest(certificate, EVP_sha256(), fingerprint.data(), nullptr);
    return fingerprint;
}

Identity::Identity(std::shared_ptr<X509> certificate, std::shared_ptr<EVP_PKEY> key)
    : certificate_(std::move(certificate)), key_(std::move(key)),
      fingerprint_(fingerprintOf(certificate_.get())) {}

std::optional<Identity> Identity::create() {
    std::shared_ptr<EVP_PKEY> key(EVP_EC_gen("P-256"), EVP_PKEY_free);
    std::shared_ptr<X509> certificate(X509_new(), X509_free);
    if (!key || !certificate) return std::nullopt;

    const Bytes serial = randomBytes(8);
    std::uint64_t number = 0;
    for (const std::uint8_t byte : serial) number = number << 8U | byte;
    X509_set_version(certificate.get(), X509_VERSION_3);
    ASN1_INTEGER_set_uint64(X509_get_serialNumber(certificate.get()), number >> 1U);
    // Começa um dia antes para tolerar relógios um pouco atrasados.
    X509_gmtime_adj(X509_getm_notBefore(certificate.get()), -60L * 60 * 24);
    X509_gmtime_adj(X509_getm_notAfter(certificate.get()), kValiditySeconds);
    X509_NAME* name = X509_get_subject_name(certificate.get());
    // Mesmo nome para todos: o certificado não identifica pessoa nem máquina.
    X509_NAME_add_entry_by_txt(name, "CN", MBSTRING_ASC,
                               reinterpret_cast<const unsigned char*>("MultiDisplay"), -1, -1, 0);
    X509_set_issuer_name(certificate.get(), name);
    if (X509_set_pubkey(certificate.get(), key.get()) != 1 ||
        X509_sign(certificate.get(), key.get(), EVP_sha256()) == 0) {
        return std::nullopt;
    }
    return Identity(std::move(certificate), std::move(key));
}

std::optional<Identity> Identity::fromSecretPem(std::string_view pem) {
    const BioPtr input(BIO_new_mem_buf(pem.data(), static_cast<int>(pem.size())), BIO_free);
    std::shared_ptr<X509> certificate(PEM_read_bio_X509(input.get(), nullptr, nullptr, nullptr),
                                      X509_free);
    std::shared_ptr<EVP_PKEY> key(PEM_read_bio_PrivateKey(input.get(), nullptr, nullptr, nullptr),
                                  EVP_PKEY_free);
    if (!certificate || !key || X509_check_private_key(certificate.get(), key.get()) != 1) {
        return std::nullopt;
    }
    return Identity(std::move(certificate), std::move(key));
}

std::string Identity::secretPem() const {
    // Memória segura do OpenSSL: o buffer intermediário é apagado ao ser liberado.
    const BioPtr output(BIO_new(BIO_s_secmem()), BIO_free);
    PEM_write_bio_X509(output.get(), certificate_.get());
    PEM_write_bio_PrivateKey(output.get(), key_.get(), nullptr, nullptr, 0, nullptr, nullptr);
    char* data = nullptr;
    const long size = BIO_get_mem_data(output.get(), &data);
    return {data, static_cast<std::size_t>(size)};
}

} // namespace md
