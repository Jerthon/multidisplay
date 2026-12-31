import AVFoundation
import SwiftUI

/// Área da tela que pertence ao computador.
struct ScreenArea: UIViewRepresentable {
    let controller: DeviceController
    /// Tamanho da tela estendida no computador.
    let display: PixelSize
    /// O toque está ligado.
    let touching: Bool

    func makeUIView(context: Context) -> ScreenAreaView { ScreenAreaView(controller) }

    func updateUIView(_ view: ScreenAreaView, context: Context) {
        view.show(display)
        // Com o toque ligado, o VoiceOver entrega os dedos à imagem em vez de só ler o nome dela.
        view.accessibilityTraits = touching ? [.updatesFrequently, .allowsDirectInteraction] : .updatesFrequently
    }
}

/// Mostra a imagem centralizada, sem distorcer, e entrega os toques ao motor em pixels desta área. O motor descarta os
/// que caem nas margens.
final class ScreenAreaView: UIView {
    private let controller: DeviceController
    private let picture = AVSampleBufferDisplayLayer()
    private var display = PixelSize()
    private var area = CGRect.zero
    private var scale: CGFloat = 1
    /// O protocolo conhece os dedos por números pequenos, um para cada lugar daqui.
    private var fingers = [ObjectIdentifier?](repeating: nil, count: 10)

    init(_ controller: DeviceController) {
        self.controller = controller
        super.init(frame: .zero)
        isMultipleTouchEnabled = true
        isAccessibilityElement = true
        accessibilityIdentifier = "imagem"
        accessibilityLabel = Texts.pictureDescription
        picture.videoGravity = .resize
        layer.addSublayer(picture)
        let center = NotificationCenter.default
        center.addObserver(
            self, selector: #selector(hidePicture), name: UIApplication.didEnterBackgroundNotification, object: nil
        )
        center.addObserver(
            self, selector: #selector(showPicture), name: UIApplication.willEnterForegroundNotification, object: nil
        )
    }

    @available(*, unavailable)
    required init?(coder: NSCoder) { fatalError("criada só pelo código") }

    func show(_ display: PixelSize) {
        guard self.display != display else { return }
        self.display = display
        setNeedsLayout()
    }

    override func layoutSubviews() {
        super.layoutSubviews()
        guard let window else { return }
        scale = window.pixelScale
        area = convert(window.pictureArea, from: nil)
        let room = PixelSize(width: Int(area.width * scale), height: Int(area.height * scale))
        let fitted = fit(display, in: room)
        // As margens são pixels inteiros: no meio de dois, as letras do computador perderiam a nitidez.
        let left = CGFloat((room.width - fitted.width) / 2)
        let top = CGFloat((room.height - fitted.height) / 2)
        withoutAnimation {
            picture.frame = CGRect(
                x: area.minX + left / scale, y: area.minY + top / scale,
                width: CGFloat(fitted.width) / scale, height: CGFloat(fitted.height) / scale
            )
        }
    }

    override func safeAreaInsetsDidChange() {
        super.safeAreaInsetsDidChange()
        setNeedsLayout()
    }

    override func didMoveToWindow() {
        super.didMoveToWindow()
        if window == nil { controller.cancelTouch() }
        controller.setLayer(window == nil ? nil : picture)
    }

    /// O iOS fotografa o aplicativo ao sair para mostrá-lo na troca de aplicativos. A foto seria uma cópia da tela do
    /// computador.
    @objc private func hidePicture() { withoutAnimation { picture.isHidden = true } }

    @objc private func showPicture() { withoutAnimation { picture.isHidden = false } }

    private func withoutAnimation(_ change: () -> Void) {
        CATransaction.begin()
        CATransaction.setDisableActions(true)
        change()
        CATransaction.commit()
    }

    // MARK: - Toque

    override func touchesBegan(_ touches: Set<UITouch>, with event: UIEvent?) { send(.down, touches) }
    override func touchesMoved(_ touches: Set<UITouch>, with event: UIEvent?) { send(.move, touches) }
    override func touchesEnded(_ touches: Set<UITouch>, with event: UIEvent?) { send(.up, touches) }
    override func touchesCancelled(_ touches: Set<UITouch>, with event: UIEvent?) { send(.cancel, touches) }

    private func send(_ phase: TouchPhase, _ touches: Set<UITouch>) {
        var contacts: [MDContact] = []
        for touch in touches {
            let finger = ObjectIdentifier(touch)
            // Um dedo além dos que o protocolo leva fica de fora até levantar.
            guard let slot = fingers.firstIndex(of: finger) ?? (phase == .down ? fingers.firstIndex(of: nil) : nil)
            else { continue }
            fingers[slot] = phase == .up || phase == .cancel ? nil : finger
            let place = touch.preciseLocation(in: self)
            contacts.append(MDContact(
                identifier: Int32(slot),
                x: Double((place.x - area.minX) * scale),
                y: Double((place.y - area.minY) * scale)
            ))
        }
        if !contacts.isEmpty { controller.touch(phase, contacts) }
    }
}
