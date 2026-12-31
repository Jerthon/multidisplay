import UIKit

/// Preferências do aparelho. O que ficou marcado com cada computador fica no motor, junto com o vínculo dele.
@MainActor
final class Settings {
    private let store: UserDefaults

    init(store: UserDefaults = .standard) {
        self.store = store
        store.register(defaults: [Key.volume: 1, Key.front: true, Key.height: 720])
    }

    /// Nome mostrado no computador. O padrão é o modelo, que não identifica a pessoa.
    var displayName: String {
        get { store.string(forKey: Key.name) ?? UIDevice.current.model }
        set { store.set(newValue, forKey: Key.name) }
    }

    var volume: Float {
        get { store.float(forKey: Key.volume) }
        set { store.set(newValue, forKey: Key.volume) }
    }

    var frontCamera: Bool {
        get { store.bool(forKey: Key.front) }
        set { store.set(newValue, forKey: Key.front) }
    }

    var cameraHeight: Int {
        get { store.integer(forKey: Key.height) }
        set { store.set(newValue, forKey: Key.height) }
    }

    var rotationLocked: Bool {
        get { store.bool(forKey: Key.lock) }
        set { store.set(newValue, forKey: Key.lock) }
    }

    /// Falso na primeira abertura depois de instalar. O Keychain, ao contrário destas preferências, sobrevive à
    /// remoção do aplicativo.
    var installed: Bool {
        get { store.bool(forKey: Key.installed) }
        set { store.set(newValue, forKey: Key.installed) }
    }

    /// Último endereço de cada computador pareado, para reconectar sem novo código.
    func address(of host: String) -> String? { addresses[host] }

    /// Verdadeiro quando o endereço é novo.
    func rememberAddress(_ address: String, of host: String) -> Bool {
        if addresses[host] == address { return false }
        addresses[host] = address
        return true
    }

    /// Descarta os endereços de computadores que deixaram de ser pareados.
    func keepAddresses(of hosts: Set<String>) {
        let known = addresses
        let kept = known.filter { hosts.contains($0.key) }
        if kept.count != known.count { addresses = kept }
    }

    private var addresses: [String: String] {
        get { store.dictionary(forKey: Key.addresses) as? [String: String] ?? [:] }
        set { store.set(newValue, forKey: Key.addresses) }
    }

    private enum Key {
        static let name = "nome"
        static let volume = "volume"
        static let front = "camera_frontal"
        static let height = "camera_altura"
        static let lock = "rotacao_travada"
        static let addresses = "enderecos"
        static let installed = "instalado"
    }
}
