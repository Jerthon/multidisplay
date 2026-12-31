import UIKit

/// Giro horário que deixa a imagem em pé, na mesma escala de `AVCaptureConnection.videoRotationAngle`. O sensor de
/// trás fica em pé com o aparelho deitado para a direita, e o da frente, com ele deitado para a esquerda.
func uprightRotation(_ orientation: UIInterfaceOrientation, front: Bool) -> Int {
    switch orientation {
    case .landscapeRight: return front ? 180 : 0
    case .landscapeLeft: return front ? 0 : 180
    case .portraitUpsideDown: return 270
    default: return 90
    }
}

/// A menor imagem oferecida que cobre a pedida ou, sem nenhuma, a maior. `offered` vai da menor para a maior.
func captureSize(_ offered: [PixelSize], covering wanted: PixelSize) -> PixelSize? {
    offered.first { $0.height >= wanted.height } ?? offered.last
}

/// O codificador reduz a imagem da câmera, mas nunca a aumenta.
func encodedSize(_ wanted: PixelSize, from captured: PixelSize) -> PixelSize {
    wanted.height > captured.height ? captured : wanted
}
