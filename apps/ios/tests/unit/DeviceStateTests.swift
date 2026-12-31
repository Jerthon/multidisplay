import XCTest

/// Lê o mesmo arquivo que os testes em C++ (tests/fixtures), para os dois lados não divergirem.
final class DeviceStateTests: XCTestCase {
    private var contract: [String: Any] = [:]

    override func setUpWithError() throws {
        let bundle = Bundle(for: DeviceStateTests.self)
        let file = try XCTUnwrap(bundle.url(forResource: "device-state", withExtension: "json"))
        contract = try XCTUnwrap(try JSONSerialization.jsonObject(with: Data(contentsOf: file)) as? [String: Any])
    }

    /// O retrato do exemplo, com `change` já feita nele.
    private func parse(_ change: (inout [String: Any]) -> Void = { _ in }) throws -> DeviceState {
        var state = try XCTUnwrap(contract["state"] as? [String: Any])
        change(&state)
        return try DeviceState.parse(JSONSerialization.data(withJSONObject: state))
    }

    func testRetratoDoMotorChegaInteiroAInterface() throws {
        let state = try parse()
        XCTAssertEqual(state, DeviceState(
            phase: .connected,
            host: "Mesa da sala é aqui",
            hostId: "00ff00ff",
            address: "192.168.0.10:47800",
            code: "012345",
            reason: .linkLost,
            features: [
                .screen: FeatureStatus(state: .on, wanted: true),
                .touch: FeatureStatus(state: .requested, wanted: true),
                .playback: FeatureStatus(state: .off, reason: .background, wanted: true),
                .microphone: FeatureStatus(state: .off, reason: .permissionDenied),
                .camera: FeatureStatus(state: .unavailable, reason: .unsupported),
            ],
            approvals: [.microphone, .camera],
            speakersName: "Tablet",
            microphoneName: "MultiDisplay Microphone",
            cameraName: "MultiDisplay Camera",
            display: PixelSize(width: 1920, height: 1200),
            video: PixelSize(width: 1280, height: 800),
            fps: 30,
            limitedBy: .congestion,
            profile: .reading,
            frontCamera: false,
            cameraHeight: 1080,
            latencyMs: 42
        ))
        XCTAssertTrue(state.inSession)
        XCTAssertTrue(state.isOn(.screen))
        XCTAssertFalse(state.isOn(.touch))
    }

    func testChaveAcompanhaAMarcaENaoSoOQueEstaLigado() throws {
        let state = try parse()
        XCTAssertEqual(Feature.allCases.filter { state.status($0).marked }, [.screen, .touch, .playback])
        XCTAssertEqual(Feature.allCases.filter { state.status($0).paused }, [.playback])
        // Um recurso que o computador não oferece mais não tem chave para mostrar marcada.
        let gone = FeatureStatus(state: .unavailable, reason: .unsupported, wanted: true)
        XCTAssertFalse(gone.marked || gone.paused)
    }

    func testSemReducaoValeAQualidadeDaConfiguracao() throws {
        let state = try parse { state in
            state["quality"] = ["video": ["w": 0, "h": 0], "fps": 30, "cause": "none"] as [String: Any]
        }
        XCTAssertEqual(state.video, PixelSize(width: 1920, height: 1200))
        XCTAssertEqual(state.fps, 60)
    }

    func testCadaNomeDoMotorTemUmValorProprioNaInterface() {
        XCTAssertEqual(Reason.allCases.map(\.rawValue), contract["reasons"] as? [String])
        XCTAssertEqual(Feature.allCases.map(\.rawValue), contract["features"] as? [String])
        XCTAssertEqual(FeatureState.allCases.map(\.rawValue), contract["feature_states"] as? [String])
        XCTAssertEqual(Phase.allCases.map(\.rawValue), contract["phases"] as? [String])
        XCTAssertEqual(Profile.allCases.map(\.rawValue), contract["profiles"] as? [String])
    }

    func testValorDesconhecidoNaoDerrubaAInterface() throws {
        let state = try parse { state in
            state["phase"] = "teleporting"
            state["reason"] = "cosmic_ray"
            state["approvals"] = ["smell", "camera"]
        }
        XCTAssertEqual(state.phase, .idle)
        XCTAssertEqual(state.reason, .nothing)
        XCTAssertEqual(state.approvals, [.camera])
    }

    func testComputadoresConfiaveis() throws {
        XCTAssertEqual(try DeviceState.parseHosts(Data("[]".utf8)), [])
        let hosts = """
        [{"id": "ab", "name": "Escritório", "allowed": ["camera"], "extra": 1},
         {"id": "cd", "name": "Sala", "allowed": []}]
        """
        XCTAssertEqual(try DeviceState.parseHosts(Data(hosts.utf8)), [
            TrustedHost(id: "ab", name: "Escritório", allowed: [.camera]),
            TrustedHost(id: "cd", name: "Sala"),
        ])
    }
}
