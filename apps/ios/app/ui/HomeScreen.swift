import SwiftUI

/// Tela inicial: como conectar, o andamento e a conferência do número.
struct HomeScreen: View {
    @ObservedObject var controller: DeviceController
    @ObservedObject var discovery: HostDiscovery
    let scan: () -> Void
    let settings: () -> Void

    @State private var typing = false

    @Environment(\.accessibilityReduceMotion) private var still

    private var state: DeviceState { controller.state }

    var body: some View {
        GeometryReader { area in
            VStack(spacing: 0) {
                header
                if area.size.width > 600 && area.size.width > area.size.height {
                    HStack(spacing: 0) {
                        desk.padding(32).frame(width: area.size.width * 0.52)
                        // Mais baixo só onde sobra altura, para ficar ao lado da mesa. A folga é fixa: se o texto fosse
                        // centralizado, um computador novo na lista moveria o botão sob o dedo.
                        conversation(top: area.size.height > 600 ? 112 : 16)
                    }
                } else {
                    desk.padding(.horizontal, 24).padding(.vertical, 16).frame(height: 190)
                    conversation(top: 16)
                }
            }
        }
        .sheet(isPresented: $typing) { AddressSheet(connect: { controller.connectAddress($0) }) }
        .onChange(of: state.phase) { phase in
            if phase != .idle { typing = false }
            UIAccessibility.post(notification: .screenChanged, argument: nil)
        }
    }

    private var header: some View {
        HStack {
            Image("logo").accessibilityLabel(Texts.appName)
            Spacer()
            GlyphButton(icon: "ajustes", description: Texts.settings, action: settings)
        }
        .padding(.leading, 24)
        .padding(.trailing, 12)
        .padding(.top, 12)
    }

    private var desk: some View {
        // Parado, o nome guardado seria o do último computador, e não o do próximo.
        let known = state.phase == .idle ? "" : state.host
        return Desk(
            approaching: state.phase != .idle,
            computer: known.isEmpty ? Texts.computer : known,
            device: controller.displayName
        )
    }

    /// Troca de assunto conforme a conexão avança, sempre no mesmo lugar da tela.
    private func conversation(top: CGFloat) -> some View {
        ZStack {
            ScrollView {
                VStack(alignment: .leading, spacing: 14) {
                    switch state.phase {
                    case .idle: choices
                    case .comparingCode: comparison
                    case .awaitingHost: progress(Texts.awaitingTitle, Texts.awaitingText)
                    default: progress(Texts.connectingTitle, Texts.connectingText)
                    }
                }
                .padding(.horizontal, 24)
                .padding(.top, top)
                .padding(.bottom, 16)
                .frame(maxWidth: 520, alignment: .leading)
                .frame(maxWidth: .infinity)
            }
            .scrollBounceBehavior(.basedOnSize)
            .id(state.phase)
            .transition(.opacity)
        }
        .animation(still ? nil : .easeInOut(duration: 0.25), value: state.phase)
    }

    /// Caminhos para conectar, do mais simples ao mais manual.
    @ViewBuilder private var choices: some View {
        Title(text: Texts.homeTitle)
        Reading(text: Texts.homeIntro)
        if let ending = state.reason.ending { Notice(ending).announcing(ending) }
        if discovery.denied {
            Notice(text: Texts.networkDenied) {
                Button(Texts.systemSettings, action: openSystemSettings).buttonStyle(.secondary())
            }
            .announcing(Texts.networkDenied)
        }
        Button(Texts.scanCode, action: scan).buttonStyle(.primary(wide: true))
        let paired = controller.trusted.filter { controller.reachable($0) }
        if !paired.isEmpty {
            Computers(
                title: Texts.pairedTitle,
                items: paired.map { host in .init(id: host.id, name: host.name) { controller.connectTrusted(host) } },
                note: Texts.pairedText
            )
        }
        if !discovery.hosts.isEmpty {
            Computers(
                title: Texts.nearbyTitle,
                items: discovery.hosts.map { host in
                    .init(id: host.id, name: host.name) { controller.connectAddress(host.address) }
                }
            )
        }
        Button(Texts.typeAddress) { typing = true }.buttonStyle(.quiet()).frame(maxWidth: .infinity)
    }

    /// Espera com explicação e saída.
    @ViewBuilder private func progress(_ title: String, _ text: String) -> some View {
        Title(text: title)
        Reading(text: text)
        Button(Texts.cancel) { controller.disconnect() }.buttonStyle(.secondary()).padding(.top, 8)
    }

    /// Os dois lados mostram o mesmo número; só a pessoa pode dizer se ele confere.
    @ViewBuilder private var comparison: some View {
        Title(text: Texts.compareTitle(state.host))
        CodeDigits(code: state.code)
        Reading(text: Texts.compareText)
        Flow(spacing: 12) {
            Button(Texts.compareSame) { controller.answerPairing(true) }.buttonStyle(.primary())
            Button(Texts.refuse) { controller.answerPairing(false) }.buttonStyle(.secondary())
        }
        .padding(.top, 8)
    }
}

private struct Title: View {
    let text: String

    @Environment(\.palette) private var palette

    var body: some View {
        Text(text).font(.heading).foregroundColor(palette.text).accessibilityAddTraits(.isHeader)
    }
}

private struct Reading: View {
    let text: String

    @Environment(\.palette) private var palette

    var body: some View { Text(text).font(.reading).foregroundColor(palette.muted) }
}

/// O número do pareamento, em grupos de três.
private struct CodeDigits: View {
    let code: String

    @Environment(\.palette) private var palette

    var body: some View {
        let groups = stride(from: 0, to: code.count, by: 3).map { String(code.dropFirst($0).prefix(3)) }
        Text(groups.joined(separator: " "))
            .font(.digits)
            .kerning(1)
            .foregroundColor(palette.accent)
            .lineLimit(1)
            .minimumScaleFactor(0.5)
            // Lido dígito a dígito, como a pessoa vai conferir na outra tela.
            .accessibilityLabel(code.map(String.init).joined(separator: " "))
            .accessibilityIdentifier("codigo")
    }
}

/// Lista de computadores, pareados ou achados na rede.
private struct Computers: View {
    struct Item: Identifiable {
        let id: String
        let name: String
        let connect: () -> Void
    }

    let title: String
    let items: [Item]
    var note: String?

    @Environment(\.palette) private var palette

    var body: some View {
        VStack(alignment: .leading, spacing: 0) {
            Text(title).font(.detail).foregroundColor(palette.muted).accessibilityAddTraits(.isHeader)
            ForEach(items) { item in
                HStack(spacing: 12) {
                    Text(item.name)
                        .font(.rowTitle)
                        .foregroundColor(palette.text)
                        .lineLimit(1)
                        .frame(maxWidth: .infinity, alignment: .leading)
                    Button(Texts.connect, action: item.connect).buttonStyle(.quiet())
                }
                // Um item só para o VoiceOver: "Conectar" sozinho não diria a quem.
                .accessibilityElement(children: .combine)
            }
            if let note { Text(note).font(.detail).foregroundColor(palette.muted) }
        }
        .padding(.top, 8)
    }
}

/// Endereço digitado, para redes em que a busca não funciona.
private struct AddressSheet: View {
    /// Falso quando o endereço não serve.
    let connect: (String) -> Bool

    @State private var address = ""
    @State private var wrong = false
    @FocusState private var focused: Bool

    @Environment(\.dismiss) private var dismiss
    @Environment(\.palette) private var palette

    var body: some View {
        ScrollView {
            VStack(alignment: .leading, spacing: 14) {
                Title(text: Texts.addressTitle)
                Reading(text: Texts.addressText)
                TextField(Texts.addressExample, text: $address)
                    .keyboardType(.numbersAndPunctuation)
                    .textInputAutocapitalization(.never)
                    .autocorrectionDisabled()
                    .submitLabel(.go)
                    .onSubmit(submit)
                    .focused($focused)
                    .accessibilityLabel(Texts.addressTitle)
                    .accessibilityIdentifier("endereco")
                    .boxed(wrong: wrong)
                if wrong {
                    Text(Texts.addressInvalid)
                        .font(.detail)
                        .foregroundColor(palette.danger)
                        .announcing(Texts.addressInvalid)
                }
                Flow(spacing: 12) {
                    Button(Texts.connect, action: submit)
                        .buttonStyle(.primary())
                        .disabled(address.allSatisfy(\.isWhitespace))
                    Button(Texts.cancel) { dismiss() }.buttonStyle(.quiet())
                }
            }
            .padding(24)
        }
        .scrollBounceBehavior(.basedOnSize)
        .presentationDetents([.medium, .large])
        .presentationBackground(palette.window)
        .onAppear { focused = true }
        .onChange(of: address) { typed in
            wrong = false
            if typed.count > Self.longest { address = String(typed.prefix(Self.longest)) }
        }
    }

    private func submit() {
        if connect(withDefaultPort(address)) { dismiss() } else { wrong = true }
    }

    private static let longest = 64
}
