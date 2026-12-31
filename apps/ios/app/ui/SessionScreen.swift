import SwiftUI

/// A segunda tela. A imagem pertence ao computador; tudo o que é local (alça, painel e pedidos) fica em camadas próprias
/// por cima, e por isso nenhum toque nelas chega ao computador.
struct SessionScreen: View {
    @ObservedObject var controller: DeviceController
    @StateObject private var access: SensorAccess
    @State private var open = false

    @Environment(\.palette) private var palette
    @Environment(\.accessibilityReduceMotion) private var still

    init(controller: DeviceController) {
        self.controller = controller
        _access = StateObject(wrappedValue: SensorAccess(controller))
    }

    private var state: DeviceState { controller.state }

    var body: some View {
        ZStack(alignment: .trailing) {
            Color.black.ignoresSafeArea()
            ScreenArea(controller: controller, display: state.display, touching: state.isOn(.touch))
                .ignoresSafeArea()
                .accessibilityHidden(open)
            if let covering { veil(covering).accessibilityHidden(open) }
            Handle(shared: Shared.all.filter { state.isOn($0.feature) }) { open = true }.accessibilityHidden(open)
            if open {
                // Fora do painel, um toque só o fecha: jamais chega ao computador.
                Color.black.opacity(0.45)
                    .ignoresSafeArea()
                    .onTapGesture { open = false }
                    .accessibilityHidden(true)
                    .transition(.opacity)
                Panel(controller: controller, access: access) { open = false }
                    .transition(.move(edge: .trailing).combined(with: .opacity))
            }
            // Por cima do painel: um pedido que chega com ele aberto precisa ser visto e respondido.
            Requests(state: state, access: access)
        }
        .animation(still ? nil : .easeOut(duration: 0.25), value: open)
        .onChange(of: open) { _ in UIAccessibility.post(notification: .screenChanged, argument: nil) }
        .task(id: state.features) { access.follow(state) }
        .onReceive(NotificationCenter.default.publisher(for: UIApplication.didEnterBackgroundNotification)) { _ in
            access.left()
        }
        .statusBarHidden()
        .defersSystemGestures(on: .all)
        // Escondida, a barra de início do iOS deixa de respeitar o adiamento dos gestos, e um arrasto na beira da imagem
        // sairia do aplicativo.
        .persistentSystemOverlays(state.isOn(.touch) ? .automatic : .hidden)
    }

    /// O que dizer enquanto não há imagem válida. Nulo quando a tela do computador está visível.
    private var covering: String? {
        let screen = state.status(.screen)
        if state.phase == .suspended { return Texts.suspended }
        if state.awaitingUnlock { return Texts.locked }
        if state.phase == .reconnecting { return Texts.reconnecting }
        if controller.picture == .failed { return Texts.pictureFailed }
        if screen.state == .requested { return Texts.screenOpening }
        if screen.paused && screen.reason == .locked { return Texts.locked }
        if screen.state != .on { return screen.reason.explanation ?? Texts.screenOff }
        return controller.picture == .hidden ? Texts.waitingPicture : nil
    }

    /// Cobre a imagem por completo: a última do computador não pode continuar exposta. O botão é o que dá para fazer ali
    /// mesmo, sem abrir o painel.
    private func veil(_ text: String) -> some View {
        let screen = state.status(.screen)
        return VStack(spacing: 24) {
            Text(text)
                .font(.subheading)
                .foregroundColor(palette.text)
                .multilineTextAlignment(.center)
                .minimumScaleFactor(0.5)
                .frame(maxWidth: 420)
                .announcing(text)
                .accessibilityIdentifier("aviso")
            if state.awaitingUnlock {
                Button(Texts.disconnect) { controller.disconnect() }.buttonStyle(.secondary())
            } else if state.phase == .connected && screen.state == .off && screen.reason != .locked {
                Button(Texts.openScreen) { controller.setFeature(.screen, on: true) }.buttonStyle(.primary())
            }
        }
        .padding(32)
        .frame(maxWidth: .infinity, maxHeight: .infinity)
        .background(palette.window.ignoresSafeArea())
    }
}

/// Como cada função que expõe a pessoa ou o computador aparece na alça.
private struct Shared: Identifiable {
    let feature: Feature
    let icon: String
    let text: String

    var id: Feature { feature }

    static let all = [
        Shared(feature: .camera, icon: "camera", text: Texts.sharingCamera),
        Shared(feature: .microphone, icon: "microfone", text: Texts.sharingMicrophone),
        Shared(feature: .touch, icon: "toque", text: Texts.sharingTouch),
    ]
}

/// Alça na borda: abre o painel e mostra, o tempo todo, o que está sendo compartilhado.
private struct Handle: View {
    let shared: [Shared]
    let open: () -> Void

    /// A alça desliza pela borda para sair de cima do que a pessoa está usando.
    @State private var shift: CGFloat = 0
    @GestureState private var drag: CGFloat = 0

    @Environment(\.palette) private var palette

    var body: some View {
        GeometryReader { area in
            let limit = area.size.height * 0.35
            let place = clamp(shift + drag, to: limit)
            let shape = UnevenRoundedRectangle(topLeadingRadius: 18, bottomLeadingRadius: 18)
            VStack(spacing: 12) {
                ForEach(shared) { icon($0.icon, size: 20).foregroundColor(palette.danger) }
                icon("painel", size: 22).foregroundColor(palette.text)
            }
            .padding(.vertical, 18)
            .frame(width: 34)
            .background(shape.fill(palette.window.opacity(0.82)))
            .overlay(shape.strokeBorder(palette.gradient, lineWidth: 1.5))
            .contentShape(Rectangle())
            .onTapGesture(perform: open)
            .gesture(
                // Na tela, e não na própria alça, que anda junto com o dedo.
                DragGesture(coordinateSpace: .global)
                    .updating($drag) { move, drag, _ in drag = move.translation.height }
                    .onEnded { shift = clamp(shift + $0.translation.height, to: limit) }
            )
            .accessibilityElement()
            .accessibilityLabel(Texts.openPanel)
            .accessibilityValue(shared.map(\.text).joined(separator: ", "))
            .accessibilityAddTraits(.isButton)
            .accessibilityIdentifier("alca")
            .accessibilityAction { open() }
            .offset(y: place)
            .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .trailing)
        }
    }

    private func icon(_ name: String, size: CGFloat) -> some View {
        Image(name).resizable().frame(width: size, height: size)
    }

    private func clamp(_ place: CGFloat, to limit: CGFloat) -> CGFloat { min(max(place, -limit), limit) }
}

/// Pedidos que esperam resposta. Só quem está com o aparelho na mão pode aprovar.
private struct Requests: View {
    let state: DeviceState
    @ObservedObject var access: SensorAccess

    var body: some View {
        // Com o texto muito grande, dois pedidos não cabem em um iPhone deitado.
        ViewThatFits(in: .vertical) {
            notices
            ScrollView { notices }
        }
        .frame(maxWidth: 460)
        .padding(16)
        .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .top)
    }

    private var notices: some View {
        VStack(spacing: 12) {
            ForEach(state.approvals, id: \.self) { feature in
                let question = feature == .camera ? Texts.askCamera(state.host) : Texts.askMicrophone(state.host)
                Notice(text: question, outlined: true) {
                    Button(Texts.allow) { access.answer(feature, approved: true) }.buttonStyle(.primary())
                    Button(Texts.refuse) { access.answer(feature, approved: false) }.buttonStyle(.secondary())
                }
                .announcing(question)
            }
            let news = access.unannounced(state)
            if !news.isEmpty { SensorsOn(sensors: news, access: access) }
        }
    }
}

/// Câmera ou microfone que ligou sozinho. Some sem pedir resposta: a alça continua mostrando o que está ligado.
private struct SensorsOn: View {
    let sensors: [Feature]
    let access: SensorAccess

    var body: some View {
        Notice(text: text, outlined: true) {
            Button(Texts.turnOff) { sensors.forEach { access.set($0, on: false) } }
                .buttonStyle(.secondary(danger: true))
            Button(Texts.understood) { access.announced(sensors) }.buttonStyle(.secondary())
        }
        .announcing(text)
        .task(id: sensors) {
            // Com o VoiceOver, não dá para saber quanto tempo a pessoa leva até os botões.
            guard !UIAccessibility.isVoiceOverRunning, (try? await Task.sleep(for: .seconds(8))) != nil else { return }
            access.announced(sensors)
        }
    }

    private var text: String {
        if sensors.count > 1 { return Texts.returnedBoth }
        return sensors.contains(.camera) ? Texts.returnedCamera : Texts.returnedMicrophone
    }
}

/// Painel de controles sobre a imagem.
private struct Panel: View {
    @ObservedObject var controller: DeviceController
    @ObservedObject var access: SensorAccess
    let close: () -> Void

    @Environment(\.palette) private var palette

    private var state: DeviceState { controller.state }

    var body: some View {
        // Também o que está em pausa: parar é a garantia de que nada disso volta sozinho.
        let sharing = Feature.allCases.contains { $0.sensitive && state.status($0).marked }
        VStack(alignment: .leading, spacing: 0) {
            HStack {
                VStack(alignment: .leading, spacing: 2) {
                    Text(state.host)
                        .font(.subheading)
                        .foregroundColor(palette.text)
                        .lineLimit(1)
                        .accessibilityAddTraits(.isHeader)
                    Text(Texts.connected).font(.detail).foregroundColor(palette.muted)
                }
                .frame(maxWidth: .infinity, alignment: .leading)
                GlyphButton(icon: "fechar", description: Texts.close, action: close)
            }
            ScrollView {
                VStack(alignment: .leading, spacing: 4) {
                    ForEach(Feature.allCases, id: \.self) { control($0) }
                    pictureControls
                }
                .padding(.trailing, 8)
            }
            .scrollBounceBehavior(.basedOnSize)
            // Sempre à vista, mesmo com a lista rolada.
            VStack(spacing: 8) {
                Button(Texts.stopSharing) { controller.stopSharing() }
                    .buttonStyle(.secondary(danger: true, wide: true))
                    .disabled(!sharing)
                Button(Texts.disconnect) { controller.disconnect() }.buttonStyle(.secondary(wide: true))
            }
            .padding(.top, 12)
            .padding(.trailing, 8)
        }
        .padding(EdgeInsets(top: 20, leading: 24, bottom: 16, trailing: 16))
        .frame(maxWidth: 380, maxHeight: .infinity)
        .background {
            UnevenRoundedRectangle(topLeadingRadius: 28, bottomLeadingRadius: 28).fill(palette.window).ignoresSafeArea()
        }
        .accessibilityElement(children: .contain)
        .accessibilityIdentifier("painel")
        .accessibilityAction(.escape, close)
    }

    /// Uma função: situação, chave e os ajustes que ela tem quando ligada.
    @ViewBuilder private func control(_ feature: Feature) -> some View {
        let status = state.status(feature)
        let blocked = access.blocked == feature
        FeatureRow(
            title: feature.title,
            status: blocked ? Texts.reasonSystemDenied : state.description(of: feature),
            checked: status.marked,
            enabled: status.state != .unavailable,
            paused: status.paused,
            alternatives: state.alternatives(of: feature),
            tag: feature.rawValue
        ) { access.set(feature, on: $0) }
        // Uma falha não se resolve sozinha, e desligar para ligar de novo não seria óbvio.
        if status.paused && [.sensorBusy, .unsupported, .internalError].contains(status.reason) {
            Button(Texts.tryAgain) { access.set(feature, on: true) }.buttonStyle(.quiet())
        }
        if blocked { Button(Texts.systemSettings, action: openSystemSettings).buttonStyle(.quiet()) }
        if feature == .playback && status.state == .on {
            Volume(volume: controller.volume) { controller.setVolume($0) }
        }
        if feature == .camera && status.state == .on { cameraControls }
    }

    /// Lente e altura da imagem.
    private var cameraControls: some View {
        VStack(alignment: .leading, spacing: 14) {
            if controller.lenses > 1 {
                Choice(
                    title: Texts.lensTitle,
                    options: [(value: true, label: Texts.lensFront), (value: false, label: Texts.lensBack)],
                    selected: state.frontCamera
                ) { controller.setCamera(front: $0, height: state.cameraHeight) }
            }
            Choice(
                title: Texts.cameraQualityTitle,
                options: [(value: 720, label: "720p"), (value: 1080, label: "1080p")],
                selected: state.cameraHeight
            ) { controller.setCamera(front: state.frontCamera, height: $0) }
        }
        .padding(.bottom, 12)
    }

    /// Prioridade entre nitidez e fluidez e trava de rotação.
    @ViewBuilder private var pictureControls: some View {
        Choice(
            title: Texts.profileTitle,
            options: [
                (value: Profile.automatic, label: Texts.profileAutomatic),
                (value: Profile.reading, label: Texts.profileReading),
                (value: Profile.fluidity, label: Texts.profileFluidity),
            ],
            selected: state.profile
        ) { controller.setProfile($0) }
            .padding(.vertical, 10)
        if RootController.locksRotation {
            FeatureRow(
                title: Texts.rotationLock, status: Texts.rotationLockText, checked: controller.rotationLocked,
                tag: "rotacao"
            ) { controller.setRotationLocked($0) }
        }
    }
}

/// Volume só deste aparelho. O mudo guarda a posição anterior para voltar a ela.
private struct Volume: View {
    let volume: Float
    let change: (Float) -> Void

    @State private var previous: Float = 1

    @Environment(\.palette) private var palette

    var body: some View {
        let muted = volume == 0
        HStack {
            GlyphButton(icon: muted ? "mudo" : "som", description: muted ? Texts.unmute : Texts.mute) {
                if !muted { previous = volume }
                change(muted ? previous : 0)
            }
            Slider(value: Binding { volume } set: { change($0) })
                .tint(palette.accent)
                .accessibilityLabel(Texts.volume)
        }
    }
}
