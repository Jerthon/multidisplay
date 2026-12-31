import AVFoundation
import UIKit

/// Une o motor aos recursos do iOS. Existe uma vez por processo e só é usado pela thread principal, que é também onde
/// chegam os avisos do motor.
@MainActor
final class DeviceController: NSObject, ObservableObject {
    @Published private(set) var state = DeviceState()
    @Published private(set) var picture = Picture.hidden
    @Published private(set) var trusted: [TrustedHost] = []
    @Published private(set) var volume: Float
    @Published private(set) var rotationLocked: Bool
    @Published private(set) var displayName: String
    /// Como a tela está girada.
    @Published private(set) var orientation = UIInterfaceOrientation.portrait

    let discovery = HostDiscovery()

    private let settings: Settings
    private let vault = IdentityVault()
    private let abilities = MediaAbilities()
    private let camera = CameraOwner()
    /// Só é nulo durante a criação deste objeto, que o motor precisa conhecer para avisar.
    private var engine: NativeEngine!

    private var webcam: WebcamEncoder?
    private var plan: CameraPlan?
    private var panel = PixelSize()
    private var densityDpi: Int32 = 0
    private var refreshHz: Int32 = 60
    private var grace = UIBackgroundTaskIdentifier.invalid
    private var inFront = true
    private var browsing = false

    override init() {
        let settings = Settings()
        self.settings = settings
        volume = settings.volume
        rotationLocked = settings.rotationLocked
        displayName = settings.displayName
        super.init()
        engine = openEngine()
        announceAbilities()
        engine.setVolume(settings.volume)
        engine.setCamera(front: settings.frontCamera, maxHeight: Int32(settings.cameraHeight))
        refreshTrusted()
        readThermalState()
        watch(ProcessInfo.thermalStateDidChangeNotification) { $0.readThermalState() }
        watch(UIApplication.didEnterBackgroundNotification) { $0.leaveFront() }
        watch(UIApplication.willEnterForegroundNotification) { $0.returnToFront() }
    }

    private func watch(_ name: Notification.Name, _ action: @escaping @MainActor (DeviceController) -> Void) {
        NotificationCenter.default.addObserver(forName: name, object: nil, queue: .main) { [weak self] _ in
            MainActor.assumeIsolated {
                if let self { action(self) }
            }
        }
    }

    // MARK: - Identidade

    /// Cria o motor com a identidade guardada ou, na primeira vez, com uma nova.
    private func openEngine() -> NativeEngine {
        if !settings.installed {
            // Quem removeu o aplicativo e o instalou de novo espera recomeçar do zero.
            IdentityVault.Item.allCases.forEach(vault.delete)
            settings.installed = true
        }
        do {
            if let secret = try vault.read(.identity),
               let engine = makeEngine(secret, trusted: try vault.read(.trusted) ?? Self.nobody, lasting: true) {
                return engine
            }
            // Sem a identidade antiga, nenhum computador reconheceria este aparelho pelos vínculos dela.
            vault.delete(.trusted)
            let secret = newIdentity()
            return makeEngine(secret, trusted: Self.nobody, lasting: vault.write(.identity, secret))!
        } catch {
            // O cofre não abriu: esta identidade vale até o aplicativo fechar, e a guardada fica intacta.
            return makeEngine(newIdentity(), trusted: Self.nobody, lasting: false)!
        }
    }

    private func newIdentity() -> Data {
        guard let secret = NativeEngine.createIdentity() else { fatalError("a biblioteca não gerou a identidade") }
        return secret
    }

    private func makeEngine(_ secret: Data, trusted: Data, lasting: Bool) -> NativeEngine? {
        NativeEngine(
            listener: self, secret: secret, name: displayName, trusted: trusted,
            saveTrusted: { [vault, weak self] json in
                // Os vínculos de uma identidade passageira só enganariam a próxima abertura.
                if lasting, !vault.write(.trusted, json) { return false }
                Task { @MainActor [weak self] in self?.refreshTrusted() }
                return true
            }
        )
    }

    private static let nobody = Data("[]".utf8)

    // MARK: - Conexão

    /// Procura computadores na rede enquanto `on` valer e o aplicativo estiver na frente.
    func browse(_ on: Bool) {
        browsing = on
        updateDiscovery()
    }

    private func updateDiscovery() {
        if browsing && inFront { discovery.start() } else { discovery.stop() }
    }

    /// Falso quando o texto não é um convite do MultiDisplay.
    func connectInvite(_ text: String) -> Bool {
        guard NativeEngine.isInvite(text) else { return false }
        engine.connect(invite: text)
        return true
    }

    /// Falso quando o texto não é um endereço da rede local.
    @discardableResult
    func connectAddress(_ address: String) -> Bool {
        engine.connect(address: address, allowPairing: true)
    }

    /// Só dá para reconectar a quem já foi alcançado.
    func reachable(_ host: TrustedHost) -> Bool { settings.address(of: host.id) != nil }

    func connectTrusted(_ host: TrustedHost) {
        guard let address = settings.address(of: host.id) else { return }
        _ = engine.connect(address: address, allowPairing: false)
    }

    func disconnect() { engine.disconnect() }

    func answerPairing(_ accepted: Bool) { engine.answerPairing(accepted) }

    func forget(_ host: TrustedHost) { engine.forget(host.id) }

    /// O computador volta a depender de uma resposta para ligar o microfone e a câmera.
    func askAgain(_ host: TrustedHost) { engine.askAgain(host.id) }

    /// Relê os pareados e esquece o endereço dos que saíram.
    private func refreshTrusted() {
        guard let hosts = try? DeviceState.parseHosts(engine.trustedHosts()) else {
            return assertionFailure("lista de pareados fora do contrato")
        }
        settings.keepAddresses(of: Set(hosts.map(\.id)))
        trusted = hosts
        standBy()
    }

    /// Diz ao motor a quem avisar que este aparelho está por perto. Ele só avisa com o aplicativo aberto e sem sessão.
    private func standBy() {
        let hosts = trusted.compactMap { host in
            settings.address(of: host.id).map { ["id": host.id, "address": $0] }
        }
        if let json = try? JSONEncoder().encode(hosts) { engine.standBy(json) }
    }

    // MARK: - Funções

    func setFeature(_ feature: Feature, on: Bool) { engine.setFeature(feature.rawValue, on: on) }

    func answerApproval(_ feature: Feature, approved: Bool) {
        engine.answerApproval(feature.rawValue, approved: approved)
    }

    /// A pessoa negou a permissão do iOS, ou outro aplicativo ocupou o recurso.
    func interrupted(_ feature: Feature, _ reason: Reason) {
        engine.interrupted(feature.rawValue, reason: reason.rawValue)
    }

    func stopSharing() { engine.stopSharing() }

    func setProfile(_ profile: Profile) { engine.setProfile(profile.rawValue) }

    /// Quantas lentes o aparelho tem: com duas, a pessoa pode alternar entre elas.
    var lenses: Int { [abilities.frontCamera, abilities.backCamera].filter { $0 }.count }

    func setCamera(front: Bool, height: Int) {
        settings.frontCamera = front
        settings.cameraHeight = height
        engine.setCamera(front: front, maxHeight: Int32(height))
    }

    func setVolume(_ volume: Float) {
        self.volume = volume
        settings.volume = volume
        engine.setVolume(volume)
    }

    func setRotationLocked(_ locked: Bool) {
        rotationLocked = locked
        settings.rotationLocked = locked
    }

    func setDisplayName(_ name: String) {
        displayName = name
        settings.displayName = name
        engine.setDisplayName(name)
    }

    // MARK: - Leitor de código

    func startScanner(
        preview: AVCaptureVideoPreviewLayer,
        found: @escaping @MainActor (String) -> Void,
        failed: @escaping @MainActor @Sendable (Reason) -> Void
    ) {
        camera.start(CodeScanner(found: found), preview: preview) { reason in
            Task { @MainActor in failed(reason) }
        }
    }

    func stopScanner() { camera.stop() }

    // MARK: - Situação do aparelho

    /// Fora da frente, o motor solta sensores, som e imagem.
    private func leaveFront() {
        inFront = false
        updateDiscovery()
        engine.setForeground(false)
        guard state.phase != .idle else { return }
        // O iOS congela em segundos quem sai da frente. O prazo deixa o motor avisar o computador, e a conexão
        // continua a mesma em uma troca rápida de aplicativo.
        endGrace()
        grace = UIApplication.shared.beginBackgroundTask(withName: "sessao") { [weak self] in self?.endGrace() }
    }

    private func returnToFront() {
        endGrace()
        inFront = true
        updateDiscovery()
        engine.setForeground(true)
    }

    private func endGrace() {
        guard grace != .invalid else { return }
        UIApplication.shared.endBackgroundTask(grace)
        grace = .invalid
    }

    /// Área disponível para a imagem, já sem o recorte da câmera, e o que a tela oferece.
    func setPanel(_ size: PixelSize, densityDpi: Int32, refreshHz: Int32) {
        if self.refreshHz != refreshHz {
            self.refreshHz = refreshHz
            announceAbilities()
        }
        guard size.valid, panel != size || self.densityDpi != densityDpi else { return }
        panel = size
        self.densityDpi = densityDpi
        engine.setPanel(width: Int32(size.width), height: Int32(size.height), densityDpi: densityDpi)
    }

    func setOrientation(_ orientation: UIInterfaceOrientation) {
        guard orientation != .unknown, self.orientation != orientation else { return }
        self.orientation = orientation
        updateCameraRotation()
    }

    private func announceAbilities() {
        // Sem câmera não há o que codificar.
        let encoder = lenses > 0 ? abilities.encoder : PixelSize()
        engine.setCapabilities(MDCapabilities(
            panelWidth: Int32(panel.width),
            panelHeight: Int32(panel.height),
            densityDpi: densityDpi,
            refreshHz: refreshHz,
            maxTouches: abilities.maxTouches,
            decoderWidth: Int32(abilities.decoder.width),
            decoderHeight: Int32(abilities.decoder.height),
            decoderFps: abilities.maxFps,
            encoderWidth: Int32(encoder.width),
            encoderHeight: Int32(encoder.height),
            encoderFps: encoder.valid ? abilities.maxFps : 0,
            frontCamera: abilities.frontCamera,
            backCamera: abilities.backCamera,
            microphone: true
        ))
    }

    /// Os quatro níveis do iOS na escala do protocolo, em que 3 reduz a imagem e 5 solta a câmera.
    private func readThermalState() {
        let status: Int32
        switch ProcessInfo.processInfo.thermalState {
        case .fair: status = 1
        case .serious: status = 3
        case .critical: status = 5
        default: status = 0
        }
        engine.setThermal(status)
    }

    // MARK: - Tela e toque

    /// Nulo solta a camada.
    func setLayer(_ layer: AVSampleBufferDisplayLayer?) { engine.setLayer(layer) }

    func touch(_ phase: TouchPhase, _ contacts: [MDContact]) {
        engine.touch(phase, contacts: contacts, count: contacts.count)
    }

    func cancelTouch() { engine.cancelTouch() }

    // MARK: - Câmera

    /// Abre, troca ou fecha a câmera conforme o plano do motor.
    private func applyCamera(_ next: CameraPlan?) {
        var previous = plan
        plan = next
        guard let next else {
            camera.stop()
            webcam = nil
            return
        }
        guard SensorPermission.granted(.camera) else {
            // Uma permissão dada "só desta vez" já não vale quando a função marcada volta. Ela para sem se desmarcar,
            // e a interface pede a permissão de novo.
            return interrupted(.camera, .nothing)
        }
        // Mudar só a taxa não interrompe a imagem.
        previous?.bitrate = next.bitrate
        if previous == next, let webcam { return webcam.setBitrate(next.bitrate) }
        updateCameraRotation()
        let encoder = WebcamEncoder(next) { [engine] frame in engine?.sendCamera(frame, epoch: next.epoch) }
        webcam = encoder
        camera.start(encoder) { [weak self] reason in
            Task { @MainActor [weak self] in self?.interrupted(.camera, reason) }
        }
    }

    /// O computador gira a imagem; daqui só vai o ângulo.
    private func updateCameraRotation() {
        guard let front = plan?.front else { return }
        engine.setCameraRotation(Int32(uprightRotation(orientation, front: front)))
    }

    /// Acompanha a sessão: a tela acesa, o endereço do computador, que só se sabe ao conectar, e a lente e a altura da
    /// câmera, que também podem ser trocadas nele.
    private func follow(_ current: DeviceState) {
        // Esperar o computador pode levar a noite toda, e aí o aparelho se apaga no tempo dele.
        UIApplication.shared.isIdleTimerDisabled = current.inSession && !current.awaitingUnlock
        guard current.phase == .connected, !current.hostId.isEmpty else { return }
        if !current.address.isEmpty, settings.rememberAddress(current.address, of: current.hostId) { standBy() }
        if settings.frontCamera != current.frontCamera { settings.frontCamera = current.frontCamera }
        if settings.cameraHeight != current.cameraHeight { settings.cameraHeight = current.cameraHeight }
    }
}

// MARK: - Avisos do motor

extension DeviceController: EngineListener {
    func onState(_ json: Data) {
        guard let next = try? DeviceState.parse(json) else {
            return assertionFailure("retrato do motor fora do contrato")
        }
        // As medidas chegam a cada segundo, e uma cópia igual redesenharia a tela à toa.
        if state != next { state = next }
        follow(next)
    }

    func onPicture(_ picture: Picture) { self.picture = picture }

    func onCameraPlan(epoch: UInt32, width: Int32, height: Int32, fps: Int32, bitrate: Int32, front: Bool) {
        let size = PixelSize(width: Int(width), height: Int(height))
        applyCamera(CameraPlan(epoch: epoch, size: size, fps: fps, bitrate: bitrate, front: front))
    }

    func onCameraClosed() { applyCamera(nil) }

    func onCameraKeyframe() { webcam?.requestKeyframe() }
}
