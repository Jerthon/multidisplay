import AVFoundation

/// Procura o código de pareamento na imagem da câmera. Nenhum quadro é guardado ou enviado. `found` recebe cada
/// código uma vez só: ele continua na imagem depois de lido, e o convite vale uma vez.
final class CodeScanner: NSObject, CameraUse {
    let front = false
    let fps: Int32 = 30

    private let found: @MainActor (String) -> Void
    private var last: String?

    init(found: @escaping @MainActor (String) -> Void) {
        self.found = found
    }

    func attach(to session: AVCaptureSession, broken: @escaping @Sendable (Reason) -> Void) throws {
        let output = AVCaptureMetadataOutput()
        guard session.canAddOutput(output) else { throw CameraFailure(reason: .unsupported) }
        session.addOutput(output)
        // Os tipos só aparecem depois que a saída entra na sessão, e pedir um que falte derruba o aplicativo.
        guard output.availableMetadataObjectTypes.contains(.qr) else { throw CameraFailure(reason: .unsupported) }
        output.metadataObjectTypes = [.qr]
        output.setMetadataObjectsDelegate(self, queue: DispatchQueue.main)
    }

    func close() {}
}

extension CodeScanner: AVCaptureMetadataOutputObjectsDelegate {
    func metadataOutput(
        _ output: AVCaptureMetadataOutput,
        didOutput metadataObjects: [AVMetadataObject],
        from connection: AVCaptureConnection
    ) {
        let codes = metadataObjects.compactMap { $0 as? AVMetadataMachineReadableCodeObject }
        guard let text = codes.compactMap(\.stringValue).first, text != last else { return }
        last = text
        MainActor.assumeIsolated { found(text) }
    }
}
