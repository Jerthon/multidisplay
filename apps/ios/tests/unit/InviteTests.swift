import XCTest

/// O que a câmera lê, entregue ao motor pela mesma ponte do aplicativo.
final class InviteTests: XCTestCase {
    private func invite(host: String = "192.168.0.10:47800") -> String {
        let token = String(repeating: "0f", count: 16)
        let fingerprint = String(repeating: "a1", count: 32)
        return "multidisplay://pair?v=1&h=\(host)&t=\(token)&f=\(fingerprint)"
    }

    func testCodigoDoComputadorServe() {
        XCTAssertTrue(NativeEngine.isInvite(invite()))
    }

    func testCodigoDeOutraCoisaOuCortadoNaoServe() {
        XCTAssertFalse(NativeEngine.isInvite(""))
        XCTAssertFalse(NativeEngine.isInvite("https://example.com/pair?v=1"))
        XCTAssertFalse(NativeEngine.isInvite(String(invite().dropLast(2))))
    }

    /// Qualquer um pode imprimir um código: este levaria o aparelho a um servidor na internet.
    func testCodigoComEnderecoDaInternetNaoServe() {
        XCTAssertFalse(NativeEngine.isInvite(invite(host: "8.8.8.8:47800")))
    }
}
