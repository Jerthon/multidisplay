import Combine
import SwiftUI

@main
final class AppDelegate: UIResponder, UIApplicationDelegate {
    /// Dura o processo inteiro: o iOS pode desmontar a tela e montar outra.
    private(set) lazy var controller = DeviceController()

    func application(
        _ application: UIApplication,
        configurationForConnecting session: UISceneSession,
        options: UIScene.ConnectionOptions
    ) -> UISceneConfiguration {
        let configuration = UISceneConfiguration(name: nil, sessionRole: session.role)
        configuration.delegateClass = SceneDelegate.self
        return configuration
    }
}

final class SceneDelegate: UIResponder, UIWindowSceneDelegate {
    var window: UIWindow?

    func scene(_ scene: UIScene, willConnectTo session: UISceneSession, options: UIScene.ConnectionOptions) {
        guard let scene = scene as? UIWindowScene,
              let delegate = UIApplication.shared.delegate as? AppDelegate
        else { return }
        let window = UIWindow(windowScene: scene)
        window.rootViewController = RootController(delegate.controller)
        window.makeKeyAndVisible()
        self.window = window
    }
}

/// Conta ao motor como é a tela e trava a rotação durante a sessão, o que o SwiftUI ainda não sabe fazer.
final class RootController: UIHostingController<Root> {
    /// Antes do iPadOS 26, um aplicativo que divide a tela com outros não podia travar a rotação.
    static var locksRotation: Bool {
        if #available(iOS 26, *) { return true }
        return UIDevice.current.userInterfaceIdiom == .phone
    }

    private let controller: DeviceController
    /// A única posição permitida enquanto a trava vale.
    private var locked: UIInterfaceOrientationMask?
    private var lock: AnyCancellable?
    private var geometry: NSKeyValueObservation?

    init(_ controller: DeviceController) {
        self.controller = controller
        super.init(rootView: Root(controller: controller))
        lock = controller.$state.map(\.inSession)
            .combineLatest(controller.$rotationLocked) { $0 && $1 }
            .removeDuplicates()
            .sink { [weak self] on in self?.lockRotation(on) }
    }

    @available(*, unavailable)
    required init?(coder: NSCoder) { fatalError("criada só pelo código") }

    override func viewIsAppearing(_ animated: Bool) {
        super.viewIsAppearing(animated)
        // Girar de um lado deitado para o outro não muda a janela, só a posição da tela.
        geometry = view.window?.windowScene?.observe(\.effectiveGeometry, options: .initial) { [weak self] _, _ in
            MainActor.assumeIsolated {
                if let self { self.describeDisplay() }
            }
        }
    }

    override func viewDidLayoutSubviews() {
        super.viewDidLayoutSubviews()
        describeDisplay()
    }

    override func viewSafeAreaInsetsDidChange() {
        super.viewSafeAreaInsetsDidChange()
        describeDisplay()
    }

    /// Conta ao motor a área, a taxa e a posição da tela, que mudam o que o computador envia.
    private func describeDisplay() {
        guard let window = view.window, let scene = window.windowScene else { return }
        let area = window.pictureArea.size
        let scale = window.pixelScale
        controller.setPanel(
            PixelSize(width: Int(area.width * scale), height: Int(area.height * scale)),
            densityDpi: Int32((160 * scale).rounded()),
            refreshHz: Int32(scene.screen.maximumFramesPerSecond)
        )
        controller.setOrientation(scene.effectiveGeometry.interfaceOrientation)
    }

    private func lockRotation(_ on: Bool) {
        locked = on ? UIInterfaceOrientationMask(rawValue: 1 << UInt(controller.orientation.rawValue)) : nil
        setNeedsUpdateOfSupportedInterfaceOrientations()
        if #available(iOS 26, *) { setNeedsUpdateOfPrefersInterfaceOrientationLocked() }
    }

    override var supportedInterfaceOrientations: UIInterfaceOrientationMask {
        locked ?? super.supportedInterfaceOrientations
    }

    @available(iOS 26, *)
    override var prefersInterfaceOrientationLocked: Bool { locked != nil }
}

/// Telas fora de uma sessão.
private enum Page {
    case home, scan, settings
}

/// Escolhe a tela conforme a sessão: conectar, ler código, ajustes ou a imagem do computador.
struct Root: View {
    @ObservedObject var controller: DeviceController

    @State private var page = Page.home

    @Environment(\.palette) private var palette

    var body: some View {
        let phase = controller.state.phase
        let browsing = page == .home && phase == .idle
        ZStack {
            palette.window.ignoresSafeArea()
            if controller.state.inSession {
                // Escura sempre: um painel claro sobre a tela do computador ofuscaria.
                SessionScreen(controller: controller).environment(\.colorScheme, .dark)
            } else {
                switch page {
                case .home:
                    HomeScreen(
                        controller: controller, discovery: controller.discovery,
                        scan: { page = .scan }, settings: { page = .settings }
                    )
                case .scan: ScanScreen(controller: controller) { page = .home }
                case .settings: SettingsScreen(controller: controller) { page = .home }
                }
            }
        }
        .tint(palette.accent)
        .task(id: browsing) { controller.browse(browsing) }
        // Uma conexão em andamento leva sempre à tela que mostra o andamento.
        .onChange(of: phase) { if $0 != .idle { page = .home } }
        .onChange(of: page) { _ in UIAccessibility.post(notification: .screenChanged, argument: nil) }
    }
}
