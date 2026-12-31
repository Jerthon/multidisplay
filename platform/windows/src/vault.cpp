// Cofre da conta (Gerenciador de Credenciais do Windows), com a identidade deste computador.
#include "md/system/vault.hpp"

#include <memory>
#include <string>

#include <windows.h>
#include <wincred.h>

#include "md/core/log.hpp"

namespace md::vault {
namespace {

constexpr const wchar_t* kTarget = L"MultiDisplay/identidade";

} // namespace

Loaded load() {
    CREDENTIALW* found = nullptr;
    if (::CredReadW(kTarget, CRED_TYPE_GENERIC, 0, &found) == 0) {
        const DWORD error = ::GetLastError();
        if (error == ERROR_NOT_FOUND) return {Status::Missing, std::nullopt};
        log::warn("cofre", "leitura falhou (código {})", error);
        return {Status::Unavailable, std::nullopt};
    }
    const std::unique_ptr<CREDENTIALW, decltype(&::CredFree)> owner(found, ::CredFree);
    std::string pem(reinterpret_cast<const char*>(found->CredentialBlob),
                    found->CredentialBlobSize);
    ::SecureZeroMemory(found->CredentialBlob, found->CredentialBlobSize);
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
    std::wstring target = kTarget;
    std::wstring user = L"MultiDisplay";
    CREDENTIALW credential{};
    credential.Type = CRED_TYPE_GENERIC;
    credential.TargetName = target.data();
    credential.UserName = user.data();
    credential.CredentialBlob = reinterpret_cast<BYTE*>(pem.data());
    credential.CredentialBlobSize = static_cast<DWORD>(pem.size());
    // Vale só neste computador: a chave o identifica, e não a pessoa.
    credential.Persist = CRED_PERSIST_LOCAL_MACHINE;
    const bool saved = ::CredWriteW(&credential, 0) != 0;
    if (!saved) log::warn("cofre", "gravação falhou (código {})", ::GetLastError());
    wipe(pem);
    return saved;
}

bool erase() {
    return ::CredDeleteW(kTarget, CRED_TYPE_GENERIC, 0) != 0 || ::GetLastError() == ERROR_NOT_FOUND;
}

} // namespace md::vault
