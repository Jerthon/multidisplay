import Foundation
import Network
import dnssd

/// Computador que se anunciou na rede. O nome não é prova de identidade: quem decide é o TLS.
struct NearbyHost: Equatable, Identifiable {
    /// O nome do anúncio, como chegou.
    let id: String
    let name: String
    let address: String
}

/// Tira do nome anunciado o que a pessoa não vê: serviria para imitar o nome de outro computador.
func readableName(_ announced: String) -> String {
    announced.replacingOccurrences(of: #"[\p{Cc}\p{Cf}\p{Zl}\p{Zp}]"#, with: "", options: .regularExpression)
}

/// O endereço por extenso ou nulo, se ele não for de uma rede local.
func localAddress(_ address: UInt32) -> String? {
    let bytes = [24, 16, 8, 0].map { shift in (address >> shift) & 0xFF }
    switch (bytes[0], bytes[1]) {
    case (10, _), (172, 16...31), (192, 168): return bytes.map { "\($0)" }.joined(separator: ".")
    default: return nil
    }
}

/// Completa com a porta fixa do MultiDisplay Host, para a pessoa digitar só o endereço.
func withDefaultPort(_ typed: String) -> String {
    let address = typed.trimmingCharacters(in: .whitespaces)
    return address.contains(":") ? address : "\(address):47800"
}

/// Procura computadores com o pareamento aberto. Só funciona enquanto a tela inicial está visível, para não ocupar o
/// rádio nem expor o aparelho sem necessidade.
@MainActor
final class HostDiscovery: ObservableObject {
    @Published private(set) var hosts: [NearbyHost] = []

    /// A pessoa negou a rede local ao aplicativo. Nenhum computador aparece, nem responde a um endereço digitado.
    @Published private(set) var denied = false

    private var browser: NWBrowser?
    private var resolvers: [String: ServiceResolver] = [:]

    func start() {
        guard browser == nil else { return }
        let browser = NWBrowser(for: .bonjour(type: Self.service, domain: Self.domain), using: NWParameters())
        browser.stateUpdateHandler = { [weak self] state in
            MainActor.assumeIsolated {
                if let self { self.follow(state) }
            }
        }
        browser.browseResultsChangedHandler = { [weak self] results, _ in
            MainActor.assumeIsolated {
                if let self { self.update(results) }
            }
        }
        browser.start(queue: .main)
        self.browser = browser
    }

    func stop() {
        browser?.cancel()
        browser = nil
        resolvers.values.forEach { $0.stop() }
        resolvers = [:]
        hosts = []
    }

    private func follow(_ state: NWBrowser.State) {
        guard browser != nil else { return }
        if case .waiting(.dns(let error)) = state {
            denied = error == DNSServiceErrorType(kDNSServiceErr_PolicyDenied)
        } else {
            denied = false
        }
    }

    private func update(_ results: Set<NWBrowser.Result>) {
        // Um aviso que já estava na fila quando a busca parou não vale mais.
        guard browser != nil else { return }
        let announced = results.compactMap { result -> String? in
            guard case .service(let name, _, _, _) = result.endpoint else { return nil }
            return name
        }.sorted()
        for (name, resolver) in resolvers where !announced.contains(name) {
            resolver.stop()
            resolvers[name] = nil
            hosts.removeAll { $0.id == name }
        }
        for name in announced where resolvers[name] == nil && resolvers.count < Self.maxHosts {
            resolvers[name] = ServiceResolver(name: name, type: Self.service, domain: Self.domain) { [weak self] address in
                self?.locate(name, at: address)
            }
        }
    }

    private func locate(_ name: String, at address: String?) {
        let index = hosts.firstIndex { $0.id == name }
        let host = address.map { NearbyHost(id: name, name: readableName(name), address: $0) }
        switch (index, host) {
        case (let index?, let host?): hosts[index] = host
        case (let index?, nil): hosts.remove(at: index)
        case (nil, let host?): hosts.append(host)
        case (nil, nil): break
        }
    }

    private static let service = "_multidisplay._tcp"
    private static let domain = "local."

    /// Qualquer equipamento da rede pode se anunciar: sem teto, um só encheria a tela e a memória.
    private static let maxHosts = 12
}

/// Acompanha o endereço IPv4 de um serviço anunciado, até `stop()`. O NWBrowser só entrega o nome dele, e a única
/// forma de o Network trocar o nome por um endereço seria abrir uma conexão.
@MainActor
private final class ServiceResolver {
    private let found: @MainActor (String?) -> Void
    private var reference: DNSServiceRef?
    private var port: UInt16 = 0
    private var addresses: [String] = []

    init(name: String, type: String, domain: String, found: @escaping @MainActor (String?) -> Void) {
        self.found = found
        // A chamada em C guarda só o ponteiro. Ela roda na fila principal e termina em `stop()`, antes deste objeto.
        let context = Unmanaged.passUnretained(self).toOpaque()
        DNSServiceResolve(&reference, 0, 0, name, type, domain, { _, _, interface, error, _, target, port, _, _, context in
            guard error == DNSServiceErrorType(kDNSServiceErr_NoError), let target, let context else { return }
            let resolver = Unmanaged<ServiceResolver>.fromOpaque(context).takeUnretainedValue()
            let host = String(cString: target)
            MainActor.assumeIsolated { resolver.resolve(host, port: UInt16(bigEndian: port), interface: interface) }
        }, context)
        DNSServiceSetDispatchQueue(reference, DispatchQueue.main)
    }

    func stop() {
        if let reference { DNSServiceRefDeallocate(reference) }
        reference = nil
    }

    private func resolve(_ host: String, port: UInt16, interface: UInt32) {
        // O sistema pede para encerrar esta etapa assim que ela responde.
        stop()
        self.port = port
        let context = Unmanaged.passUnretained(self).toOpaque()
        let protocols = DNSServiceProtocol(kDNSServiceProtocol_IPv4)
        DNSServiceGetAddrInfo(&reference, 0, interface, protocols, host, { _, flags, _, error, _, address, _, context in
            guard error == DNSServiceErrorType(kDNSServiceErr_NoError), let address, let context,
                  address.pointee.sa_family == sa_family_t(AF_INET)
            else { return }
            let number = address.withMemoryRebound(to: sockaddr_in.self, capacity: 1) {
                UInt32(bigEndian: $0.pointee.sin_addr.s_addr)
            }
            let added = flags & DNSServiceFlags(kDNSServiceFlagsAdd) != 0
            let resolver = Unmanaged<ServiceResolver>.fromOpaque(context).takeUnretainedValue()
            MainActor.assumeIsolated { resolver.update(number, added: added) }
        }, context)
        DNSServiceSetDispatchQueue(reference, DispatchQueue.main)
    }

    private func update(_ number: UInt32, added: Bool) {
        guard let address = localAddress(number) else { return }
        addresses.removeAll { $0 == address }
        if added { addresses.append(address) }
        found(addresses.first.map { "\($0):\(port)" })
    }
}
