import Foundation

/// Funções da sessão. O valor é o nome usado pelo motor.
enum Feature: String, CaseIterable {
    case screen, touch, playback, microphone, camera

    /// Expõe a pessoa ou o computador e, por isso, aparece no indicador permanente.
    var sensitive: Bool { self == .touch || self == .microphone || self == .camera }
}

/// Os quatro estados do consentimento, iguais nos dois lados.
enum FeatureState: String, CaseIterable {
    case unavailable, off, requested, on
}

/// Por que algo terminou, foi recusado ou perdeu qualidade.
enum Reason: String, CaseIterable {
    case nothing = "none" // `none` se confundiria com o opcional vazio do Swift
    case userRequest = "user_request"
    case permissionDenied = "permission_denied"
    case sensorBusy = "sensor_busy"
    case unsupported
    case linkLost = "link_lost"
    case unreachable
    case background
    case locked
    case revoked
    case timeout
    case protocolError = "protocol_error"
    case notPaired = "not_paired"
    case busy
    case congestion
    case thermal
    case performance
    case replaced
    case internalError = "internal"
}

/// Etapa da conexão.
enum Phase: String, CaseIterable {
    case idle
    case connecting
    case comparingCode = "comparing_code"
    case awaitingHost = "awaiting_host"
    case connected
    case suspended
    case reconnecting
}

/// O que preservar quando falta desempenho.
enum Profile: String, CaseIterable {
    case automatic, reading, fluidity
}

/// Situação de uma função e o motivo dela. `wanted` diz que ela ficou marcada, mesmo que não possa ligar agora.
struct FeatureStatus: Equatable {
    var state = FeatureState.unavailable
    var reason = Reason.nothing
    var wanted = false

    /// Marcada e parada, por uma queda, pelo calor ou por outro aplicativo.
    var paused: Bool { wanted && state == .off }

    /// Como a chave aparece.
    var marked: Bool { paused || state == .on || state == .requested }
}

/// Dimensões em pixels.
struct PixelSize: Equatable, Decodable {
    var width = 0
    var height = 0

    var valid: Bool { width > 0 && height > 0 }

    private enum CodingKeys: String, CodingKey {
        case width = "w"
        case height = "h"
    }
}

/// Computador em que este aparelho confia e os sensores que ele liga sem perguntar.
struct TrustedHost: Equatable, Identifiable {
    let id: String
    let name: String
    var allowed: [Feature] = []
}

/// Tudo o que a interface mostra sobre a sessão, sempre copiado do motor.
struct DeviceState: Equatable {
    var phase = Phase.idle
    var host = ""
    var hostId = ""
    var address = ""
    var code = ""
    var reason = Reason.nothing
    var features: [Feature: FeatureStatus] = [:]
    var approvals: [Feature] = []
    var speakersName = ""
    var microphoneName = ""
    var cameraName = ""
    var display = PixelSize()
    var video = PixelSize()
    var fps = 0
    var limitedBy = Reason.nothing
    var profile = Profile.automatic
    var frontCamera = true
    var cameraHeight = 720
    var latencyMs = 0

    func status(_ feature: Feature) -> FeatureStatus { features[feature] ?? FeatureStatus() }
    func isOn(_ feature: Feature) -> Bool { status(feature).state == .on }

    /// Há uma sessão em andamento, mesmo que momentaneamente sem sinal.
    var inSession: Bool { phase == .connected || phase == .suspended || phase == .reconnecting }

    /// O computador está bloqueado ou dormindo, e a conexão continua quando ele voltar.
    var awaitingUnlock: Bool { phase == .reconnecting && reason == .locked }
}

extension DeviceState {
    /// Um nome que esta versão não conhece vira o valor neutro.
    static func parse(_ json: Data) throws -> DeviceState {
        let root = try decoder.decode(Snapshot.self, from: json)
        let features = Feature.allCases.compactMap { feature -> (Feature, FeatureStatus)? in
            root.features[feature.rawValue].map { status in
                (feature, FeatureStatus(
                    state: FeatureState(rawValue: status.state) ?? .unavailable,
                    reason: Reason(rawValue: status.reason) ?? .nothing,
                    wanted: status.wanted
                ))
            }
        }
        // Depois de uma redução, vale a qualidade anunciada; antes dela, a da configuração.
        let reduced = root.quality.video.valid
        return DeviceState(
            phase: Phase(rawValue: root.phase) ?? .idle,
            host: root.host,
            hostId: root.hostId,
            address: root.address,
            code: root.code,
            reason: Reason(rawValue: root.reason) ?? .nothing,
            features: Dictionary(uniqueKeysWithValues: features),
            approvals: root.approvals.compactMap(Feature.init(rawValue:)),
            speakersName: root.names.speakers,
            microphoneName: root.names.microphone,
            cameraName: root.names.camera,
            display: root.screen.display,
            video: reduced ? root.quality.video : root.screen.video,
            fps: reduced ? root.quality.fps : root.screen.fps,
            limitedBy: Reason(rawValue: root.quality.cause) ?? .nothing,
            profile: Profile(rawValue: root.profile) ?? .automatic,
            frontCamera: root.camera.front,
            cameraHeight: root.camera.height,
            latencyMs: Int(root.latencyMs)
        )
    }

    static func parseHosts(_ json: Data) throws -> [TrustedHost] {
        try decoder.decode([Host].self, from: json).map { host in
            TrustedHost(id: host.id, name: host.name, allowed: host.allowed.compactMap(Feature.init(rawValue:)))
        }
    }

    private static var decoder: JSONDecoder {
        let decoder = JSONDecoder()
        decoder.keyDecodingStrategy = .convertFromSnakeCase
        return decoder
    }
}

/// O retrato como o motor o escreve. O exemplo está em `tests/fixtures/device-state.json`.
private struct Snapshot: Decodable {
    struct Status: Decodable {
        let state: String
        let reason: String
        let wanted: Bool
    }

    struct Names: Decodable {
        let speakers: String
        let microphone: String
        let camera: String
    }

    struct Screen: Decodable {
        let display: PixelSize
        let video: PixelSize
        let fps: Int
    }

    struct Quality: Decodable {
        let video: PixelSize
        let fps: Int
        let cause: String
    }

    struct Camera: Decodable {
        let front: Bool
        let height: Int
    }

    let phase: String
    let host: String
    let hostId: String
    let address: String
    let code: String
    let reason: String
    let features: [String: Status]
    let approvals: [String]
    let names: Names
    let screen: Screen
    let quality: Quality
    let profile: String
    let camera: Camera
    let latencyMs: Double
}

private struct Host: Decodable {
    let id: String
    let name: String
    let allowed: [String]
}
