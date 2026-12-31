import UIKit
import XCTest

/// Tamanho e giro da imagem da câmera.
final class CameraGeometryTests: XCTestCase {
    private let hd = PixelSize(width: 1280, height: 720)
    private let fullHd = PixelSize(width: 1920, height: 1080)

    func testImagemEmPeEmQualquerPosicaoDoAparelho() {
        let turns: [UIInterfaceOrientation] = [.portrait, .landscapeRight, .portraitUpsideDown, .landscapeLeft]
        XCTAssertEqual(turns.map { uprightRotation($0, front: false) }, [90, 0, 270, 180])
        XCTAssertEqual(turns.map { uprightRotation($0, front: true) }, [90, 180, 270, 0])
    }

    func testCapturaAMenorImagemQueCobreAPedida() {
        XCTAssertEqual(captureSize([hd, fullHd], covering: hd), hd)
        XCTAssertEqual(captureSize([fullHd], covering: hd), fullHd)
        XCTAssertEqual(captureSize([hd], covering: fullHd), hd)
        XCTAssertNil(captureSize([], covering: hd))
    }

    func testCodificadorReduzMasNuncaAumenta() {
        XCTAssertEqual(encodedSize(hd, from: fullHd), hd)
        XCTAssertEqual(encodedSize(fullHd, from: hd), hd)
    }
}
