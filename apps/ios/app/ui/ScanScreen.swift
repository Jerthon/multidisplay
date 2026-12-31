import AVFoundation
import SwiftUI

/// Lê o QR Code do computador. A câmera só abre aqui e fecha ao sair.
struct ScanScreen: View {
    @ObservedObject var controller: DeviceController
    let close: () -> Void

    @State private var granted = false
    @State private var problem: Reason? = nil
    @State private var foreign = false

    @Environment(\.palette) private var palette

    var body: some View {
        GeometryReader { area in
            VStack(spacing: 16) {
                Text(Texts.scanTitle)
                    .font(.heading)
                    .foregroundColor(palette.text)
                    .accessibilityAddTraits(.isHeader)
                Text(message ?? Texts.scanText)
                    .font(.reading)
                    .foregroundColor(palette.muted)
                    .frame(maxWidth: 480)
                    .announcing(message)
                if granted && problem == nil {
                    // A proporção das câmeras da Apple, em pé ou deitada como a tela.
                    viewfinder.aspectRatio(area.size.width > area.size.height ? 4 / 3 : 3 / 4, contentMode: .fit)
                } else if problem == .permissionDenied {
                    Button(Texts.systemSettings, action: openSystemSettings).buttonStyle(.secondary())
                }
            }
            .multilineTextAlignment(.center)
            .padding(24)
            .frame(width: area.size.width, height: area.size.height)
        }
        .overlay(alignment: .topTrailing) {
            GlyphButton(icon: "fechar", description: Texts.close, action: close).padding(8)
        }
        .accessibilityAction(.escape, close)
        .task {
            granted = await SensorPermission.ask(.camera)
            if !granted { problem = .permissionDenied }
        }
    }

    private var message: String? {
        if let problem { return problem == .permissionDenied ? Texts.scanDenied : problem.explanation }
        return foreign ? Texts.scanForeign : nil
    }

    /// Visor com a moldura da tela do logotipo.
    private var viewfinder: some View {
        CameraPreview(orientation: controller.orientation) { layer in
            controller.startScanner(
                preview: layer,
                // Sai na hora: uma recusa rápida volta ao repouso antes que a tela perceba a mudança de fase, e quem
                // explica o motivo é a tela inicial.
                found: { text in if controller.connectInvite(text) { close() } else { foreign = true } },
                failed: { problem = $0 }
            )
        }
        .onDisappear { controller.stopScanner() }
        .clipShape(RoundedRectangle(cornerRadius: 28))
        .overlay { RoundedRectangle(cornerRadius: 28).strokeBorder(palette.gradient, lineWidth: 8) }
        .accessibilityHidden(true)
    }
}

/// A imagem da câmera, de pé em qualquer posição da tela.
private struct CameraPreview: UIViewRepresentable {
    let orientation: UIInterfaceOrientation
    let start: (AVCaptureVideoPreviewLayer) -> Void

    func makeUIView(context: Context) -> CameraPreviewView {
        let view = CameraPreviewView()
        start(view.preview)
        return view
    }

    func updateUIView(_ view: CameraPreviewView, context: Context) { view.orientation = orientation }
}

private final class CameraPreviewView: UIView {
    var orientation = UIInterfaceOrientation.portrait {
        didSet { turn() }
    }

    override class var layerClass: AnyClass { AVCaptureVideoPreviewLayer.self }
    var preview: AVCaptureVideoPreviewLayer { layer as! AVCaptureVideoPreviewLayer }

    init() {
        super.init(frame: .zero)
        preview.videoGravity = .resizeAspectFill
        // Antes de a câmera entrar na sessão não há o que girar.
        NotificationCenter.default.addObserver(
            self, selector: #selector(started), name: AVCaptureSession.didStartRunningNotification, object: nil
        )
    }

    @available(*, unavailable)
    required init?(coder: NSCoder) { fatalError("criada só pelo código") }

    /// Chega na fila da câmera.
    @objc private nonisolated func started() {
        Task { @MainActor in turn() }
    }

    private func turn() {
        guard let connection = preview.connection else { return }
        let angle = CGFloat(uprightRotation(orientation, front: false))
        if #available(iOS 17, *) {
            if connection.isVideoRotationAngleSupported(angle) { connection.videoRotationAngle = angle }
        } else if connection.isVideoOrientationSupported,
                  let upright = AVCaptureVideoOrientation(rawValue: orientation.rawValue) {
            // Os dois tipos numeram as posições do mesmo jeito.
            connection.videoOrientation = upright
        }
    }
}
