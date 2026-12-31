import XCTest

/// O nome e o endereço de um computador próximo vêm de qualquer equipamento da rede.
final class HostDiscoveryTests: XCTestCase {
    func testNomeComumPassaInteiro() {
        XCTAssertEqual(readableName("Mesa da sala é aqui 🖥"), "Mesa da sala é aqui 🖥")
    }

    func testQuebrasDeLinhaMarcasDeDirecaoEInvisiveisSomem() {
        XCTAssertEqual(readableName("PC\u{200B} da\n\u{202E} sala\u{2028}\u{FEFF}"), "PC da sala")
    }

    func testSoServeEnderecoDaRedeLocal() {
        XCTAssertEqual(localAddress(0x0A00_0001), "10.0.0.1")
        XCTAssertEqual(localAddress(0xAC10_0001), "172.16.0.1")
        XCTAssertEqual(localAddress(0xAC1F_FFFE), "172.31.255.254")
        XCTAssertEqual(localAddress(0xC0A8_000A), "192.168.0.10")
        XCTAssertNil(localAddress(0x0808_0808))
        XCTAssertNil(localAddress(0xAC20_0001))
    }

    func testEnderecoDigitadoSemPortaRecebeAPadrao() {
        XCTAssertEqual(withDefaultPort(" 192.168.0.10 "), "192.168.0.10:47800")
        XCTAssertEqual(withDefaultPort("192.168.0.10:5000"), "192.168.0.10:5000")
    }
}
