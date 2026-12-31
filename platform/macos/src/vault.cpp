// As chaves do macOS, onde fica a identidade deste computador.
#include "md/system/vault.hpp"

#include <string>
#include <utility>

#include <Security/Security.h>

#include "md/core/log.hpp"
#include "md/macos/cf.hpp"

namespace md::vault {
namespace {

const CFStringRef kService = CFSTR("MultiDisplay");
const CFStringRef kAccount = CFSTR("host-identity");

// O item fica nas chaves de início de sessão, que não saem deste computador. O outro cofre do macOS só
// aceita programas assinados com uma conta de desenvolvedor.
cf::Owned<CFDictionaryRef> place() {
    return cf::dictionary({{kSecClass, kSecClassGenericPassword},
                           {kSecAttrService, kService},
                           {kSecAttrAccount, kAccount}});
}

bool done(OSStatus status, const char* action) {
    if (status == errSecSuccess) return true;
    log::warn("cofre", "{} falhou (código {})", action, status);
    return false;
}

} // namespace

Loaded load() {
    const auto query = cf::dictionary({{kSecClass, kSecClassGenericPassword},
                                       {kSecAttrService, kService},
                                       {kSecAttrAccount, kAccount},
                                       {kSecMatchLimit, kSecMatchLimitOne},
                                       {kSecReturnData, kCFBooleanTrue}});
    CFTypeRef found = nullptr;
    const OSStatus status = SecItemCopyMatching(query.get(), &found);
    const cf::Owned<CFDataRef> data(static_cast<CFDataRef>(found));
    if (status == errSecItemNotFound) return {Status::Missing, std::nullopt};
    if (!done(status, "leitura") || !data) return {Status::Unavailable, std::nullopt};
    std::string pem(reinterpret_cast<const char*>(CFDataGetBytePtr(data.get())),
                    static_cast<std::size_t>(CFDataGetLength(data.get())));
    auto identity = Identity::fromSecretPem(pem);
    wipe(pem);
    if (!identity) {
        log::warn("cofre", "a identidade guardada está ilegível e será substituída");
        return {Status::Missing, std::nullopt};
    }
    return {Status::Ok, std::move(identity)};
}

bool store(const Identity& identity) {
    std::string pem = identity.secretPem();
    // Aponta para o mesmo texto: nenhuma cópia da chave sobra na memória.
    const cf::Owned<CFDataRef> secret(
        CFDataCreateWithBytesNoCopy(nullptr, reinterpret_cast<const UInt8*>(pem.data()),
                                    static_cast<CFIndex>(pem.size()), kCFAllocatorNull));
    const auto change = cf::dictionary({{kSecValueData, secret.get()}});
    OSStatus status = SecItemUpdate(place().get(), change.get());
    if (status == errSecItemNotFound) {
        const auto item = cf::dictionary({{kSecClass, kSecClassGenericPassword},
                                          {kSecAttrService, kService},
                                          {kSecAttrAccount, kAccount},
                                          {kSecAttrLabel, kService},
                                          {kSecValueData, secret.get()}});
        status = SecItemAdd(item.get(), nullptr);
    }
    wipe(pem);
    return done(status, "gravação");
}

bool erase() {
    const OSStatus status = SecItemDelete(place().get());
    return status == errSecItemNotFound || done(status, "remoção");
}

} // namespace md::vault
