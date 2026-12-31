import UIKit
import XCTest

/// Lugar e tamanho da imagem do computador na tela.
final class ScreenGeometryTests: XCTestCase {
    private func size(_ width: Int, _ height: Int) -> PixelSize { PixelSize(width: width, height: height) }

    func testImagemCabeInteiraSemDistorcer() {
        XCTAssertEqual(fit(size(1280, 800), in: size(1920, 1200)), size(1920, 1200))
        XCTAssertEqual(fit(size(1280, 720), in: size(1920, 1200)), size(1920, 1080))
        XCTAssertEqual(fit(size(1920, 1080), in: size(1200, 1920)), size(1200, 675))
    }

    func testAntesDaPrimeiraImagemAAreaFicaInteira() {
        XCTAssertEqual(fit(size(0, 0), in: size(1920, 1200)), size(1920, 1200))
        XCTAssertEqual(fit(size(1280, 720), in: size(0, 0)), size(0, 0))
    }

    func testImagemDesviaDoRecorteDoIPhone() {
        let upright = UIEdgeInsets(top: 62, left: 0, bottom: 34, right: 0)
        XCTAssertEqual(pictureInsets(upright, phone: true), upright)
        let lying = UIEdgeInsets(top: 0, left: 62, bottom: 21, right: 62)
        XCTAssertEqual(pictureInsets(lying, phone: true), UIEdgeInsets(top: 0, left: 62, bottom: 0, right: 62))
    }

    func testSemRecorteAImagemOcupaATelaToda() {
        XCTAssertEqual(pictureInsets(UIEdgeInsets(top: 20, left: 0, bottom: 0, right: 0), phone: true), .zero)
        XCTAssertEqual(pictureInsets(UIEdgeInsets(top: 24, left: 0, bottom: 20, right: 0), phone: false), .zero)
    }
}
