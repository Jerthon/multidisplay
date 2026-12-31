import SwiftUI

/// Ajustes do aparelho: nome, computadores pareados e licenças.
struct SettingsScreen: View {
    @ObservedObject var controller: DeviceController
    let close: () -> Void

    @State private var licenses = false

    @Environment(\.palette) private var palette

    var body: some View {
        ScrollView {
            VStack(alignment: .leading, spacing: 28) {
                HStack(spacing: 8) {
                    GlyphButton(icon: "voltar", description: Texts.back, action: close)
                    Text(Texts.settings)
                        .font(.heading)
                        .foregroundColor(palette.text)
                        .accessibilityAddTraits(.isHeader)
                }
                section(Texts.nameTitle, Texts.nameText) {
                    NameField(name: controller.displayName) { controller.setDisplayName($0) }
                }
                section(Texts.pairedComputers, controller.trusted.isEmpty ? Texts.pairedNone : nil) {
                    ForEach(controller.trusted) { host in
                        Paired(host: host) { controller.askAgain(host) } forget: { controller.forget(host) }
                    }
                }
                section(Texts.about, Texts.aboutPrivacy) {
                    Text(Texts.aboutVersion(Self.version)).font(.detail).foregroundColor(palette.muted)
                    Button(Texts.licenses) { licenses = true }.buttonStyle(.quiet())
                }
            }
            .padding(.horizontal, 24)
            .padding(.vertical, 12)
            .frame(maxWidth: 600, alignment: .leading)
            .frame(maxWidth: .infinity)
        }
        .scrollBounceBehavior(.basedOnSize)
        .scrollDismissesKeyboard(.interactively)
        .accessibilityAction(.escape, close)
        .sheet(isPresented: $licenses) { LicensesSheet() }
    }

    /// Título, explicação e conteúdo de um ajuste.
    private func section<Content: View>(
        _ title: String, _ text: String?, @ViewBuilder content: () -> Content
    ) -> some View {
        VStack(alignment: .leading, spacing: 8) {
            Text(title).font(.subheading).foregroundColor(palette.text).accessibilityAddTraits(.isHeader)
            if let text { Text(text).font(.reading).foregroundColor(palette.muted) }
            content()
        }
    }

    private static let version =
        Bundle.main.object(forInfoDictionaryKey: "CFBundleShortVersionString") as? String ?? ""
}

/// Nome mostrado no computador. Só vale depois de salvar.
private struct NameField: View {
    let name: String
    let rename: (String) -> Void

    @State private var typed: String

    init(name: String, rename: @escaping (String) -> Void) {
        self.name = name
        self.rename = rename
        _typed = State(initialValue: name)
    }

    var body: some View {
        let trimmed = typed.trimmingCharacters(in: .whitespaces)
        HStack(spacing: 12) {
            TextField(Texts.nameTitle, text: $typed)
                .submitLabel(.done)
                .accessibilityIdentifier("nome")
                .boxed()
            Button(Texts.save) { rename(trimmed) }
                .buttonStyle(.primary())
                .disabled(trimmed.isEmpty || trimmed == name)
        }
        .onChange(of: typed) { if $0.count > Self.longest { typed = String($0.prefix(Self.longest)) } }
    }

    /// Limite do protocolo para nomes; o motor remove caracteres de controle.
    private static let longest = 40
}

/// Um computador e o que ele pode ligar sem perguntar. Esquecer pede confirmação no próprio lugar, porque encerra a
/// sessão e não tem volta.
private struct Paired: View {
    let host: TrustedHost
    let askAgain: () -> Void
    let forget: () -> Void

    @State private var confirming = false

    @Environment(\.palette) private var palette

    var body: some View {
        VStack(alignment: .leading, spacing: 4) {
            HStack {
                Text(host.name)
                    .font(.rowTitle)
                    .foregroundColor(palette.text)
                    .lineLimit(1)
                    .frame(maxWidth: .infinity, alignment: .leading)
                if !confirming {
                    Button(Texts.forget) { confirming = true }
                        .buttonStyle(.quiet(danger: true))
                        .accessibilityLabel(Texts.forgetHost(host.name))
                }
            }
            if confirming {
                Notice(text: Texts.forgetConfirm(host.name)) {
                    Button(Texts.forget, action: forget).buttonStyle(.secondary(danger: true))
                    Button(Texts.keep) { confirming = false }.buttonStyle(.secondary())
                }
                .announcing(Texts.forgetConfirm(host.name))
            } else if let allowed {
                HStack {
                    Text(allowed)
                        .font(.detail)
                        .foregroundColor(palette.muted)
                        .frame(maxWidth: .infinity, alignment: .leading)
                    Button(Texts.askAgain, action: askAgain).buttonStyle(.quiet())
                }
            }
        }
    }

    private var allowed: String? {
        if host.allowed.count > 1 { return Texts.pairedAllowsBoth }
        if host.allowed.contains(.camera) { return Texts.pairedAllowsCamera }
        return host.allowed.isEmpty ? nil : Texts.pairedAllowsMicrophone
    }
}

/// Textos das licenças que acompanham o aplicativo.
private struct LicensesSheet: View {
    @State private var paragraphs: [String] = []

    @Environment(\.dismiss) private var dismiss
    @Environment(\.palette) private var palette

    var body: some View {
        VStack(alignment: .leading, spacing: 0) {
            HStack {
                Text(Texts.licenses)
                    .font(.subheading)
                    .accessibilityAddTraits(.isHeader)
                    .frame(maxWidth: .infinity, alignment: .leading)
                GlyphButton(icon: "fechar", description: Texts.close) { dismiss() }
            }
            .padding(EdgeInsets(top: 16, leading: 24, bottom: 8, trailing: 12))
            ScrollView {
                // Separados porque juntos dariam um texto mais alto do que o sistema consegue desenhar.
                LazyVStack(alignment: .leading, spacing: 12) {
                    ForEach(paragraphs.indices, id: \.self) { Text(paragraphs[$0]) }
                }
                .font(.detail)
                .textSelection(.enabled)
                .padding(.horizontal, 24)
                .padding(.bottom, 24)
            }
        }
        .foregroundColor(palette.text)
        .presentationBackground(palette.window)
        .onAppear {
            guard let file = Bundle.main.url(forResource: "licencas", withExtension: "txt") else { return }
            let text = (try? String(contentsOf: file, encoding: .utf8)) ?? ""
            paragraphs = text.components(separatedBy: "\n\n")
        }
    }
}
