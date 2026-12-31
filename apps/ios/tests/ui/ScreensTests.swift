import UIKit
import XCTest

/// Usa o aplicativo no simulador como uma pessoa usaria. tools/ios.sh diz em que endereço está o computador de ensaio
/// (`MD_ENDERECO`) e onde guardar as fotos (`MD_FOTOS`, o começo do caminho de cada uma).
final class ScreensTests: XCTestCase {
    private let environment = ProcessInfo.processInfo.environment

    override func setUp() { continueAfterFailure = false }

    /// Na esteira, a tela do momento é o que sobra para entender a falha.
    override func record(_ issue: XCTIssue) {
        MainActor.assumeIsolated { try? photograph("falha") }
        super.record(issue)
    }

    @MainActor func testTelasSemComputador() throws {
        let app = launch()
        XCTAssertTrue(app.staticTexts["Conecte ao computador"].waitForExistence(timeout: 10))
        try photograph("inicio")
        XCUIDevice.shared.orientation = .landscapeLeft
        try photograph("inicio-deitado")
        XCUIDevice.shared.orientation = .portrait

        tap(app.buttons["Ajustes"])
        XCTAssertTrue(app.textFields["nome"].waitForExistence(timeout: 10))
        try photograph("ajustes")
        tap(app.buttons["Licenças de terceiros"])
        let first = NSPredicate(format: "label BEGINSWITH %@", "MultiDisplay\nCopyright")
        XCTAssertTrue(app.descendants(matching: .any).matching(first).firstMatch.waitForExistence(timeout: 10))
        try photograph("licencas")
        tap(app.buttons["Fechar"])
        tap(app.buttons["Voltar"])

        tap(app.buttons["Ler código do computador"])
        allow()
        XCTAssertTrue(app.staticTexts["Aponte para o código"].waitForExistence(timeout: 10))
        try photograph("leitor") // sem câmera no simulador, com o aviso no lugar dela
        tap(app.buttons["Fechar"])

        tap(app.buttons["Digitar endereço"])
        fill(app.textFields["endereco"], with: "8.8.8.8")
        let refusal = app.staticTexts["Digite um endereço da rede local, como 192.168.0.10."]
        XCTAssertTrue(refusal.waitForExistence(timeout: 10))
        try photograph("endereco")
        tap(app.buttons["Cancelar"])
        XCTAssertTrue(app.staticTexts["Conecte ao computador"].waitForExistence(timeout: 10))
    }

    @MainActor func testSessaoComUmComputador() throws {
        guard let address = environment["MD_ENDERECO"] else { throw XCTSkip("falta o computador de ensaio") }
        let app = launch()
        tap(app.buttons["Digitar endereço"])
        fill(app.textFields["endereco"], with: address)
        XCTAssertTrue(app.staticTexts["codigo"].waitForExistence(timeout: 30))
        try photograph("numero")
        tap(app.buttons["O número é igual"])
        let handle = app.buttons["alca"]
        XCTAssertTrue(handle.waitForExistence(timeout: 30))
        XCTAssertTrue(pictureShows(), "a imagem do computador aparece")
        XCTAssertFalse(app.staticTexts["aviso"].exists)
        try photograph("sessao")

        tap(handle)
        tap(app.switches["touch"].firstMatch)
        try photograph("painel")
        tap(app.buttons["Fechar"])
        XCTAssertTrue(touchComesOn(handle))
        let picture = app.descendants(matching: .any)["imagem"].firstMatch
        picture.coordinate(withNormalizedOffset: CGVector(dx: 0.5, dy: 0.5)).press(
            forDuration: 0.1, thenDragTo: picture.coordinate(withNormalizedOffset: CGVector(dx: 0.4, dy: 0.4))
        )
        picture.pinch(withScale: 1.5, velocity: 1)

        XCUIDevice.shared.orientation = .landscapeLeft
        try photograph("sessao-deitada")
        XCUIDevice.shared.orientation = .portrait
        XCUIDevice.shared.press(.home)
        try photograph("fora")
        app.activate()
        XCTAssertTrue(touchComesOn(handle), "o que estava marcado volta sozinho")
        XCTAssertTrue(pictureShows(), "a imagem volta com o aplicativo")

        tap(handle)
        let sound = app.switches["playback"].firstMatch
        tap(sound)
        let on = XCTNSPredicateExpectation(predicate: NSPredicate(format: "value == '1'"), object: sound)
        XCTAssertEqual(XCTWaiter.wait(for: [on], timeout: 30), .completed, "o som fica marcado")
        try photograph("som")
        tap(app.buttons["Desconectar"])
        XCTAssertTrue(app.staticTexts["Já pareados"].waitForExistence(timeout: 10))
        try photograph("pareado")

        // A linha é um item só para o VoiceOver, com o botão na ponta. Quem já pareou não confere outro número.
        let known = NSPredicate(format: "label BEGINSWITH %@", "Computador de ensaio")
        let row = app.descendants(matching: .any).matching(known).firstMatch
        row.coordinate(withNormalizedOffset: CGVector(dx: 0.9, dy: 0.5)).tap()
        XCTAssertTrue(touchComesOn(handle), "o que estava marcado volta sozinho")
        XCTAssertTrue(pictureShows(), "a imagem aparece na segunda conexão")
        tap(handle)
        tap(app.buttons["Desconectar"])

        tap(app.buttons["Ajustes"])
        tap(app.buttons["Esquecer Computador de ensaio"])
        tap(app.buttons["Esquecer"])
        XCTAssertTrue(app.staticTexts["Nenhum computador pareado ainda."].waitForExistence(timeout: 10))
    }

    // MARK: - Gestos

    @MainActor private func launch() -> XCUIApplication {
        let app = XCUIApplication(bundleIdentifier: "br.multidisplay.ios")
        app.launch()
        allow()
        return app
    }

    /// Responde que sim ao que o iOS perguntar. A última opção é sempre a que permite.
    @MainActor private func allow() {
        let question = XCUIApplication(bundleIdentifier: "com.apple.springboard").alerts.firstMatch
        guard question.waitForExistence(timeout: 5) else { return }
        question.buttons.element(boundBy: question.buttons.count - 1).tap()
    }

    /// Como uma pessoa: só toca no que já responde. Durante uma reconexão, as chaves do painel ficam desativadas.
    @MainActor private func tap(_ element: XCUIElement, file: StaticString = #filePath, line: UInt = #line) {
        let ready = XCTNSPredicateExpectation(
            predicate: NSPredicate(format: "exists == true AND enabled == true"), object: element
        )
        XCTAssertEqual(XCTWaiter.wait(for: [ready], timeout: 30), .completed, file: file, line: line)
        element.tap()
    }

    @MainActor private func fill(_ field: XCUIElement, with text: String) {
        tap(field)
        field.typeText(text)
        XCTAssertEqual(field.value as? String, text, "o que foi digitado chega inteiro ao campo")
        field.typeText("\n")
    }

    /// A alça diz, para o VoiceOver, o que está ligado.
    @MainActor private func touchComesOn(_ handle: XCUIElement) -> Bool {
        let on = XCTNSPredicateExpectation(
            predicate: NSPredicate(format: "exists == true AND value CONTAINS 'toque'"), object: handle
        )
        return XCTWaiter.wait(for: [on], timeout: 30) == .completed
    }

    /// O computador de ensaio desenha um fundo azul. O aplicativo saber que entregou os quadros não prova que eles
    /// apareceram, e por isso vale a cor no meio da tela.
    @MainActor private func pictureShows() -> Bool {
        let limit = Date(timeIntervalSinceNow: 30)
        repeat {
            if let screen = XCUIScreen.main.screenshot().image.cgImage, blueInTheMiddle(of: screen) { return true }
            Thread.sleep(forTimeInterval: 0.5)
        } while Date() < limit
        return false
    }

    private func blueInTheMiddle(of screen: CGImage) -> Bool {
        let middle = CGRect(x: screen.width / 2, y: screen.height / 2, width: 1, height: 1)
        guard let point = screen.cropping(to: middle), let canvas = CGContext(
            data: nil, width: 1, height: 1, bitsPerComponent: 8, bytesPerRow: 4,
            space: CGColorSpaceCreateDeviceRGB(), bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue
        ) else { return false }
        canvas.draw(point, in: CGRect(x: 0, y: 0, width: 1, height: 1))
        guard let pixel = canvas.data?.assumingMemoryBound(to: UInt8.self) else { return false }
        return pixel[2] > 150 && pixel[0] < 100
    }

    @MainActor private func photograph(_ name: String) throws {
        guard let start = environment["MD_FOTOS"] else { return }
        Thread.sleep(forTimeInterval: 2) // o que ainda se move sairia borrado
        let image = XCUIScreen.main.screenshot().image
        // Com o aparelho deitado, a foto vem de lado, com o giro só anotado.
        let upright = UIGraphicsImageRenderer(size: image.size).pngData { _ in image.draw(at: .zero) }
        try upright.write(to: URL(fileURLWithPath: "\(start)\(name).png"))
    }
}
