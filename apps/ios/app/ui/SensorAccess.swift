import SwiftUI

/// Liga e desliga funções passando pela permissão do iOS quando ela é necessária. A permissão só é pedida quando a
/// função vai ser usada.
@MainActor
final class SensorAccess: ObservableObject {
    /// Função que o iOS bloqueou. A interface explica como liberar.
    @Published private(set) var blocked: Feature?

    /// O que a pessoa já sabe que está ligado, porque foi ela quem ligou ou porque leu o aviso.
    @Published private var known: Set<Feature> = []

    private let controller: DeviceController
    /// Há uma pergunta do iOS na tela.
    private var asking = false

    init(_ controller: DeviceController) {
        self.controller = controller
    }

    /// Escolha feita pela pessoa neste aparelho.
    func set(_ feature: Feature, on: Bool) {
        blocked = nil
        if !on { return controller.setFeature(feature, on: false) }
        withPermission(feature) { [self] granted in
            if granted { controller.setFeature(feature, on: true) } else { blocked = feature }
        }
    }

    /// Resposta a um pedido vindo do computador.
    func answer(_ feature: Feature, approved: Bool) {
        if !approved { return controller.answerApproval(feature, approved: false) }
        withPermission(feature) { [self] granted in
            if !granted { blocked = feature }
            controller.answerApproval(feature, approved: granted)
        }
    }

    /// Câmera e microfone que ligaram sem ninguém pedir agora neste aparelho.
    func unannounced(_ state: DeviceState) -> [Feature] {
        [.camera, .microphone].filter { state.isOn($0) && !known.contains($0) }
    }

    func announced(_ features: [Feature]) { known.formUnion(features) }

    /// Quem saiu e voltou ao aplicativo precisa ser avisado de novo.
    func left() { known.removeAll() }

    /// Acompanha o que muda sem passar por aqui. O que está marcado e perdeu a permissão do iOS, dada só por uma vez,
    /// volta a pedi-la; o que foi desmarcado volta a ser novidade quando ligar.
    func follow(_ state: DeviceState) {
        known = known.filter { state.status($0).marked }
        let stopped = Feature.allCases.first { state.status($0).paused && !SensorPermission.granted($0) }
        guard !asking, let feature = stopped else { return }
        withPermission(feature) { [self] granted in
            if granted { return controller.setFeature(feature, on: true) }
            blocked = feature
            controller.interrupted(feature, .permissionDenied)
        }
    }

    private func withPermission(_ feature: Feature, _ action: @escaping (Bool) -> Void) {
        known.insert(feature)
        if SensorPermission.granted(feature) { return action(true) }
        asking = true
        Task {
            let granted = await SensorPermission.ask(feature)
            asking = false
            action(granted)
        }
    }
}

/// Os ajustes deste aplicativo no iOS, onde a pessoa muda uma permissão que já negou.
@MainActor
func openSystemSettings() {
    guard let page = URL(string: UIApplication.openSettingsURLString) else { return }
    UIApplication.shared.open(page)
}

extension View {
    /// Faz o VoiceOver ler o que mudou sem a pessoa tocar em nada.
    func announcing(_ text: String?) -> some View {
        task(id: text) {
            // O foco, que anda sozinho quando a tela muda, calaria um anúncio feito no mesmo instante.
            guard let text, (try? await Task.sleep(for: .milliseconds(600))) != nil else { return }
            UIAccessibility.post(notification: .announcement, argument: text)
        }
    }
}
