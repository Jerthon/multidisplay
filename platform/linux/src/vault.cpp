// Cofre de senhas da conta (libsecret), com a identidade e as autorizações da tela.
#include "md/linux/vault.hpp"

#include <format>

#include <libsecret/secret.h>

#include "md/core/log.hpp"
#include "md/host/settings.hpp"

namespace md::vault {
namespace {

constexpr const char* kIdentity = "host-identity";

const SecretSchema* schema() {
    static const SecretSchema value = [] {
        SecretSchema s{};
        s.name = "br.multidisplay.Identity";
        s.flags = SECRET_SCHEMA_NONE;
        s.attributes[0] = {"kind", SECRET_SCHEMA_ATTRIBUTE_STRING};
        return s;
    }();
    return &value;
}

// O primeiro aparelho fica com o nome sem número, que já estava em uso quando só havia um.
std::string screenKind(std::int32_t number, bool withTouch) {
    const std::string kind = withTouch ? "screen-touch-permission" : "screen-permission";
    return number == 1 ? kind : std::format("{}-{}", kind, number);
}

// O texto do erro pode trazer dados do cofre; só o código vai para o registro.
bool failed(GError* error, const char* action) {
    if (error == nullptr) return false;
    log::warn("cofre", "{} falhou (código {})", action, error->code);
    g_error_free(error);
    return true;
}

// Vazio se não houver nada guardado; sem valor quando o cofre não respondeu.
std::optional<std::string> lookup(const char* kind) {
    GError* error = nullptr;
    gchar* secret = secret_password_lookup_sync(schema(), nullptr, &error, "kind", kind, nullptr);
    if (failed(error, "leitura")) return std::nullopt;
    std::string value = secret != nullptr ? secret : "";
    secret_password_free(secret); // zera a memória antes de liberar
    return value;
}

bool save(const char* kind, const char* label, const std::string& secret) {
    GError* error = nullptr;
    secret_password_store_sync(schema(), SECRET_COLLECTION_DEFAULT, label, secret.c_str(), nullptr,
                               &error, "kind", kind, nullptr);
    return !failed(error, "gravação");
}

bool clear(const char* kind) {
    GError* error = nullptr;
    secret_password_clear_sync(schema(), nullptr, &error, "kind", kind, nullptr);
    return !failed(error, "remoção");
}

} // namespace

Loaded load() {
    std::optional<std::string> secret = lookup(kIdentity);
    if (!secret) return {Status::Unavailable, std::nullopt};
    if (secret->empty()) return {Status::Missing, std::nullopt};
    auto identity = Identity::fromSecretPem(*secret);
    wipe(*secret);
    if (!identity) {
        log::warn("cofre", "a identidade guardada está ilegível e será substituída");
        return {Status::Missing, std::nullopt};
    }
    return {Status::Ok, std::move(identity)};
}

bool store(const Identity& identity) {
    std::string pem = identity.secretPem();
    const bool saved = save(kIdentity, "MultiDisplay", pem);
    wipe(pem);
    return saved;
}

std::string screenToken(std::int32_t number, bool withTouch) {
    return lookup(screenKind(number, withTouch).c_str()).value_or("");
}

void keepScreenToken(std::int32_t number, bool withTouch, const std::string& token) {
    const std::string kind = screenKind(number, withTouch);
    if (token.empty()) {
        (void)clear(kind.c_str());
    } else {
        (void)save(kind.c_str(), "MultiDisplay: autorização da tela", token);
    }
}

void forgetScreenTokens(std::int32_t number) {
    keepScreenToken(number, true, "");
    keepScreenToken(number, false, "");
}

void forgetScreenTokens() {
    for (std::int32_t number = 1; number <= kMaxDevices; ++number) forgetScreenTokens(number);
}

bool erase() {
    forgetScreenTokens();
    return clear(kIdentity);
}

} // namespace md::vault
