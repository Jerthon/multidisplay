import Foundation
import os
import Security

/// Guarda no Keychain a chave privada do aparelho e os computadores pareados. Só abre com o aparelho
/// desbloqueado e não vai para o backup, para o iCloud nem para outro aparelho.
struct IdentityVault {
    enum Item: String, CaseIterable {
        case identity = "identidade"
        case trusted = "vinculos"
    }

    /// O Keychain não abriu. O que está guardado continua lá.
    struct Closed: Error {}

    /// Nulo quando não há nada guardado.
    func read(_ item: Item) throws -> Data? {
        var query = key(of: item)
        query[kSecReturnData] = true
        var found: CFTypeRef?
        let status = SecItemCopyMatching(query as CFDictionary, &found)
        switch status {
        case errSecSuccess: return found as? Data
        case errSecItemNotFound: return nil
        default:
            Self.log.warning("o cofre do sistema não abriu: \(status, privacy: .public)")
            throw Closed()
        }
    }

    /// Falso quando o cofre do sistema recusa.
    func write(_ item: Item, _ content: Data) -> Bool {
        let values: [CFString: Any] = [
            kSecValueData: content,
            kSecAttrAccessible: kSecAttrAccessibleWhenUnlockedThisDeviceOnly,
        ]
        var status = SecItemUpdate(key(of: item) as CFDictionary, values as CFDictionary)
        if status == errSecItemNotFound {
            let whole = key(of: item).merging(values) { _, new in new }
            status = SecItemAdd(whole as CFDictionary, nil)
        }
        if status != errSecSuccess {
            Self.log.warning("o cofre do sistema recusou a gravação: \(status, privacy: .public)")
        }
        return status == errSecSuccess
    }

    func delete(_ item: Item) {
        SecItemDelete(key(of: item) as CFDictionary)
    }

    private func key(of item: Item) -> [CFString: Any] {
        [
            kSecClass: kSecClassGenericPassword,
            kSecAttrService: "br.multidisplay.ios",
            kSecAttrAccount: item.rawValue,
        ]
    }

    private static let log = Logger(subsystem: "br.multidisplay.ios", category: "cofre")
}
