import UIKit
import XCTest

/// Preferências lembradas entre uma abertura e outra, em uma gaveta só dos testes.
final class SettingsTests: XCTestCase {
    private let drawer = "br.multidisplay.testes"

    override func setUp() { UserDefaults.standard.removePersistentDomain(forName: drawer) }
    override func tearDown() { UserDefaults.standard.removePersistentDomain(forName: drawer) }

    /// As preferências como o aplicativo as encontra ao abrir.
    @MainActor private func reopen() throws -> Settings {
        Settings(store: try XCTUnwrap(UserDefaults(suiteName: drawer)))
    }

    @MainActor func testPrimeiraAberturaTemOsPadroes() throws {
        let settings = try reopen()
        XCTAssertEqual(settings.displayName, UIDevice.current.model)
        XCTAssertEqual(settings.volume, 1)
        XCTAssertTrue(settings.frontCamera)
        XCTAssertEqual(settings.cameraHeight, 720)
        XCTAssertFalse(settings.rotationLocked)
        XCTAssertFalse(settings.installed)
    }

    @MainActor func testEscolhasContinuamNaProximaAbertura() throws {
        let before = try reopen()
        before.displayName = "Tela da sala"
        before.volume = 0.25
        before.frontCamera = false
        before.cameraHeight = 1080
        before.rotationLocked = true
        before.installed = true
        let after = try reopen()
        XCTAssertEqual(after.displayName, "Tela da sala")
        XCTAssertEqual(after.volume, 0.25)
        XCTAssertFalse(after.frontCamera)
        XCTAssertEqual(after.cameraHeight, 1080)
        XCTAssertTrue(after.rotationLocked)
        XCTAssertTrue(after.installed)
    }

    @MainActor func testCadaComputadorTemOProprioEndereco() throws {
        let settings = try reopen()
        XCTAssertNil(settings.address(of: "ab"))
        XCTAssertTrue(settings.rememberAddress("192.168.0.10:47800", of: "ab"))
        XCTAssertFalse(settings.rememberAddress("192.168.0.10:47800", of: "ab"), "repetido não é novidade")
        XCTAssertTrue(settings.rememberAddress("192.168.0.11:47800", of: "ab"))
        XCTAssertTrue(settings.rememberAddress("192.168.0.12:47800", of: "cd"))
        let after = try reopen()
        XCTAssertEqual(after.address(of: "ab"), "192.168.0.11:47800")
        XCTAssertEqual(after.address(of: "cd"), "192.168.0.12:47800")
    }

    @MainActor func testComputadorEsquecidoPerdeOEndereco() throws {
        let settings = try reopen()
        _ = settings.rememberAddress("192.168.0.10:47800", of: "ab")
        _ = settings.rememberAddress("192.168.0.12:47800", of: "cd")
        settings.keepAddresses(of: ["cd"])
        XCTAssertNil(settings.address(of: "ab"))
        XCTAssertEqual(settings.address(of: "cd"), "192.168.0.12:47800")
    }
}
