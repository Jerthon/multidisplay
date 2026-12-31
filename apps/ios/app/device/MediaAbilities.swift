import AVFoundation
import UIKit

/// O que o aparelho consegue oferecer, consultado uma vez por abertura do aplicativo.
@MainActor
struct MediaAbilities {
    let frontCamera = CameraOwner.find(front: true) != nil
    let backCamera = CameraOwner.find(front: false) != nil

    /// O iOS não informa o limite. No iPhone, um sexto dedo cancela os outros cinco.
    let maxTouches: Int32 = UIDevice.current.userInterfaceIdiom == .pad ? 10 : 5

    /// Todo aparelho com iOS 16 decodifica H.264 até o nível 5.1 em hardware.
    let decoder = PixelSize(width: 4096, height: 2304)
    let encoder = PixelSize(width: 1920, height: 1080)
    let maxFps: Int32 = 60
}

/// Permissões do iOS que cada função exige além do consentimento no aplicativo.
enum SensorPermission {
    /// Nulo para as funções que não exigem nenhuma.
    static func media(of feature: Feature) -> AVMediaType? {
        switch feature {
        case .microphone: return .audio
        case .camera: return .video
        case .screen, .touch, .playback: return nil
        }
    }

    static func granted(_ feature: Feature) -> Bool {
        media(of: feature).map { AVCaptureDevice.authorizationStatus(for: $0) == .authorized } ?? true
    }

    /// O iOS só pergunta uma vez. Depois disso, a resposta é a que estiver nos ajustes dele.
    @MainActor
    static func ask(_ feature: Feature) async -> Bool {
        guard let media = media(of: feature) else { return true }
        return await AVCaptureDevice.requestAccess(for: media)
    }
}
