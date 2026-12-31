import AVFoundation

/// A câmera não abriu ou foi tomada. O motivo vai para a interface dos dois lados.
struct CameraFailure: Error {
    let reason: Reason
}

/// Quem vai receber as imagens: o leitor de código ou o codificador da webcam.
protocol CameraUse: AnyObject {
    var front: Bool { get }
    var fps: Int32 { get }

    /// Põe o destino das imagens na sessão, que já tem a câmera. `broken` encerra o uso se o destino parar de
    /// funcionar, para a câmera não ficar ligada à toa.
    func attach(to session: AVCaptureSession, broken: @escaping @Sendable (Reason) -> Void) throws
    func close()
}

/// Único dono do sensor. Um uso novo só começa depois que o anterior soltou a câmera, para o leitor de código e a
/// webcam nunca disputarem o mesmo sensor.
final class CameraOwner: @unchecked Sendable {
    private struct Running {
        let session: AVCaptureSession
        let use: CameraUse
        let preview: AVCaptureVideoPreviewLayer?
        let failed: @Sendable (Reason) -> Void
        let watchers: [NSObjectProtocol]
    }

    /// Abrir e fechar a câmera prende a thread por centenas de milissegundos. Tudo o que muda fica nesta fila.
    private let queue = DispatchQueue(label: "br.multidisplay.ios.camera", qos: .userInitiated)
    private var current: Running?

    /// Substitui o uso atual. `failed` é chamado na fila da câmera se o sensor falhar. Só na thread principal.
    func start(
        _ use: CameraUse, preview: AVCaptureVideoPreviewLayer? = nil, failed: @escaping @Sendable (Reason) -> Void
    ) {
        let session = AVCaptureSession()
        // Ligar a camada também configura a sessão, e o iOS derruba o aplicativo se ela for iniciada nessa hora: por
        // isso a camada entra antes de tudo e só sai depois de a sessão parar.
        preview?.session = session
        queue.async { [self] in
            release()
            current = Running(session: session, use: use, preview: preview, failed: failed, watchers: watch(session))
            do {
                let camera = try configure(session, for: use)
                try hold(use.fps, on: camera)
                session.startRunning()
            } catch {
                release()
                failed(Self.reason(of: error))
            }
        }
    }

    func stop() {
        queue.async { [self] in release() }
    }

    /// Câmera principal do lado pedido.
    static func find(front: Bool) -> AVCaptureDevice? {
        AVCaptureDevice.default(.builtInWideAngleCamera, for: .video, position: front ? .front : .back)
    }

    private func release() {
        guard let running = current else { return }
        current = nil
        running.watchers.forEach { NotificationCenter.default.removeObserver($0) }
        running.session.stopRunning()
        running.use.close()
        if let preview = running.preview { DispatchQueue.main.async { preview.session = nil } }
    }

    private func fail(_ session: AVCaptureSession, _ reason: Reason) {
        queue.async { [self] in
            // O aviso pode ser de um uso que já deu lugar a outro.
            guard let running = current, running.session === session else { return }
            release()
            running.failed(reason)
        }
    }

    private func configure(_ session: AVCaptureSession, for use: CameraUse) throws -> AVCaptureDevice {
        guard let camera = Self.find(front: use.front) else { throw CameraFailure(reason: .unsupported) }
        session.beginConfiguration()
        defer { session.commitConfiguration() }
        // Por padrão, a câmera trocaria a saída e o microfone que o som do aplicativo está usando.
        session.automaticallyConfiguresApplicationAudioSession = false
        // Sem isto, a câmera para quando o iPad mostra outro aplicativo ao lado deste.
        if session.isMultitaskingCameraAccessSupported { session.isMultitaskingCameraAccessEnabled = true }
        let input = try AVCaptureDeviceInput(device: camera)
        guard session.canAddInput(input) else { throw CameraFailure(reason: .unsupported) }
        session.addInput(input)
        try use.attach(to: session) { [weak self, weak session] reason in
            if let self, let session { fail(session, reason) }
        }
        return camera
    }

    /// Ritmo constante: a exposição não pode alongar o intervalo entre quadros. Vale depois de a configuração ser
    /// aplicada, que devolve a taxa ao padrão do formato.
    private func hold(_ fps: Int32, on camera: AVCaptureDevice) throws {
        let rate = Double(fps)
        let supported = camera.activeFormat.videoSupportedFrameRateRanges
            .contains { $0.minFrameRate <= rate && rate <= $0.maxFrameRate }
        guard supported else { return }
        try camera.lockForConfiguration()
        camera.activeVideoMinFrameDuration = CMTime(value: 1, timescale: fps)
        camera.activeVideoMaxFrameDuration = CMTime(value: 1, timescale: fps)
        camera.unlockForConfiguration()
    }

    private func watch(_ session: AVCaptureSession) -> [NSObjectProtocol] {
        let center = NotificationCenter.default
        let interrupted = center.addObserver(
            forName: AVCaptureSession.wasInterruptedNotification, object: session, queue: nil
        ) { [weak self, weak session] notification in
            if let self, let session, let reason = Self.reason(ofInterruption: notification) { fail(session, reason) }
        }
        let broken = center.addObserver(
            forName: AVCaptureSession.runtimeErrorNotification, object: session, queue: nil
        ) { [weak self, weak session] notification in
            guard let self, let session else { return }
            let error = notification.userInfo?[AVCaptureSessionErrorKey] as? Error
            fail(session, error.map(Self.reason(of:)) ?? .internalError)
        }
        return [interrupted, broken]
    }

    private static func reason(ofInterruption notification: Notification) -> Reason? {
        let value = notification.userInfo?[AVCaptureSessionInterruptionReasonKey] as? Int
        switch value.flatMap(AVCaptureSession.InterruptionReason.init(rawValue:)) {
        case .videoDeviceInUseByAnotherClient, .videoDeviceNotAvailableWithMultipleForegroundApps: return .sensorBusy
        case .videoDeviceNotAvailableDueToSystemPressure: return .thermal
        default: return nil // fora da frente, quem solta a câmera é o motor
        }
    }

    private static func reason(of error: Error) -> Reason {
        if let failure = error as? CameraFailure { return failure.reason }
        switch (error as? AVError)?.code {
        case .applicationIsNotAuthorizedToUseDevice: return .permissionDenied
        case .deviceAlreadyUsedByAnotherSession, .deviceInUseByAnotherApplication: return .sensorBusy
        default: return .internalError
        }
    }
}
