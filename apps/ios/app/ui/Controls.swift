import SwiftUI

/// Botão em forma de pílula. Deve haver no máximo um principal por tela; o discreto fica no meio de um texto ou lista.
/// `danger` marca o que interrompe algo em uso.
struct PillStyle: ButtonStyle {
    enum Weight { case primary, secondary, quiet }

    let weight: Weight
    var danger = false
    var wide = false

    func makeBody(configuration: Configuration) -> some View {
        PillLabel(style: self, label: configuration.label, pressed: configuration.isPressed)
    }
}

extension ButtonStyle where Self == PillStyle {
    static func primary(wide: Bool = false) -> PillStyle { PillStyle(weight: .primary, wide: wide) }
    static func secondary(danger: Bool = false, wide: Bool = false) -> PillStyle {
        PillStyle(weight: .secondary, danger: danger, wide: wide)
    }
    static func quiet(danger: Bool = false) -> PillStyle { PillStyle(weight: .quiet, danger: danger) }
}

private struct PillLabel: View {
    let style: PillStyle
    let label: ButtonStyleConfiguration.Label
    let pressed: Bool

    @Environment(\.palette) private var palette
    @Environment(\.isEnabled) private var enabled

    var body: some View {
        let color = style.danger ? palette.danger : palette.accent
        let quiet = style.weight == .quiet
        let primary = style.weight == .primary
        label
            .font(.action)
            .multilineTextAlignment(.center)
            .foregroundColor(primary ? palette.accentInk : enabled ? color : palette.muted)
            .padding(.horizontal, quiet ? 12 : 24)
            .padding(.vertical, quiet ? 8 : 14)
            .frame(maxWidth: style.wide ? .infinity : nil, minHeight: quiet ? 48 : 52)
            .background {
                switch style.weight {
                case .primary: Capsule().fill(color)
                case .secondary: Capsule().strokeBorder(enabled ? color : palette.line, lineWidth: 1.5)
                case .quiet: EmptyView()
                }
            }
            .contentShape(Capsule())
            .opacity(pressed ? 0.6 : primary && !enabled ? 0.4 : 1)
    }
}

/// Botão só com ícone. A descrição é lida pelo VoiceOver.
struct GlyphButton: View {
    let icon: String
    let description: String
    let action: () -> Void

    @Environment(\.palette) private var palette

    var body: some View {
        Button(action: action) {
            Image(icon).foregroundColor(palette.text).frame(width: 48, height: 48).contentShape(Rectangle())
        }
        .buttonStyle(.plain)
        .accessibilityLabel(description)
    }
}

extension View {
    /// Caixa de um campo de texto.
    func boxed(wrong: Bool = false) -> some View { modifier(FieldBox(wrong: wrong)) }
}

private struct FieldBox: ViewModifier {
    let wrong: Bool

    @Environment(\.palette) private var palette

    func body(content: Content) -> some View {
        let edge = wrong ? palette.danger : palette.line
        content
            .font(.reading)
            .foregroundColor(palette.text)
            .padding(.horizontal, 16)
            .frame(minHeight: 52)
            .background(RoundedRectangle(cornerRadius: 12).fill(palette.surface))
            .overlay(RoundedRectangle(cornerRadius: 12).strokeBorder(edge, lineWidth: wrong ? 2 : 1))
    }
}

/// Linha de uma função: nome, situação por extenso e chave. A linha inteira responde ao toque. `paused` tira a cor da
/// chave sem mudar a posição: marcada, mas parada por enquanto. `alternatives` são os textos que tomam sozinhos o lugar
/// de `status`.
struct FeatureRow: View {
    let title: String
    let status: String
    let checked: Bool
    var enabled = true
    var paused = false
    var alternatives: [String] = []
    /// Como o teste de interface acha esta linha.
    let tag: String
    let change: (Bool) -> Void

    @Environment(\.palette) private var palette

    var body: some View {
        Button { change(!checked) } label: {
            HStack(spacing: 16) {
                VStack(alignment: .leading, spacing: 2) {
                    Text(title).font(.rowTitle).foregroundColor(palette.text)
                    // A altura já é a do maior deles: com a lista andando sozinha, o toque em uma chave cairia na
                    // vizinha.
                    ZStack(alignment: .topLeading) {
                        ForEach(alternatives, id: \.self) { Text($0).hidden() }
                        Text(status).foregroundColor(palette.muted)
                    }
                    .font(.detail)
                }
                .multilineTextAlignment(.leading)
                .frame(maxWidth: .infinity, alignment: .leading)
                SwitchMark(checked: checked, paused: paused)
            }
            .padding(.vertical, 10)
            .contentShape(Rectangle())
        }
        .buttonStyle(.plain)
        .opacity(enabled ? 1 : 0.5)
        // Para o VoiceOver, a linha é uma chave comum do sistema.
        .accessibilityRepresentation {
            Toggle(isOn: Binding { checked } set: { change($0) }) {
                Text(title)
                Text(status)
            }
            .accessibilityIdentifier(tag)
        }
        .disabled(!enabled)
    }
}

/// A chave do sistema não tem o estado do meio, em que a função está marcada e parada.
private struct SwitchMark: View {
    let checked: Bool
    let paused: Bool

    @Environment(\.palette) private var palette

    var body: some View {
        let working = checked && !paused
        let edge = checked ? palette.accent : palette.muted
        Capsule()
            .fill(working ? palette.accent : .clear)
            .overlay { Capsule().strokeBorder(edge, lineWidth: 2) }
            .overlay(alignment: checked ? .trailing : .leading) {
                Circle().fill(working ? palette.accentInk : edge).padding(6)
            }
            .frame(width: 52, height: 32)
            .animation(.easeOut(duration: 0.15), value: checked)
    }
}

/// Escolha única entre poucas opções, todas à vista.
struct Choice<Value: Hashable>: View {
    let title: String
    let options: [(value: Value, label: String)]
    let selected: Value
    let select: (Value) -> Void

    @Environment(\.palette) private var palette

    var body: some View {
        VStack(alignment: .leading, spacing: 8) {
            Text(title).font(.detail).foregroundColor(palette.muted)
            Flow(spacing: 8) {
                ForEach(options, id: \.value) { chip($0.value, $0.label) }
            }
        }
        .frame(maxWidth: .infinity, alignment: .leading)
    }

    private func chip(_ value: Value, _ label: String) -> some View {
        let chosen = value == selected
        return Button { select(value) } label: {
            Text(label)
                .font(.action)
                .foregroundColor(chosen ? palette.accentInk : palette.text)
                .padding(.horizontal, 18)
                .frame(minWidth: 64, minHeight: 48)
                .background(Capsule().fill(chosen ? palette.accent : .clear))
                .overlay(Capsule().strokeBorder(chosen ? palette.accent : palette.line, lineWidth: 1))
                .contentShape(Capsule())
        }
        .buttonStyle(.plain)
        .accessibilityAddTraits(chosen ? .isSelected : [])
    }
}

/// Aviso ou pedido que precisa ser visto agora, com as respostas logo abaixo. `outlined` o destaca sobre a imagem do
/// computador.
struct Notice<Actions: View>: View {
    let text: String
    var outlined = false
    @ViewBuilder let actions: Actions

    @Environment(\.palette) private var palette

    var body: some View {
        VStack(alignment: .leading, spacing: 14) {
            Text(text).font(.reading).foregroundColor(palette.text)
            if Actions.self != EmptyView.self { Flow(spacing: 10) { actions } }
        }
        .frame(maxWidth: .infinity, alignment: .leading)
        .padding(20)
        .background(RoundedRectangle(cornerRadius: 20).fill(palette.surface))
        .overlay {
            if outlined { RoundedRectangle(cornerRadius: 20).strokeBorder(palette.gradient, lineWidth: 1.5) }
        }
    }
}

extension Notice where Actions == EmptyView {
    init(_ text: String) {
        self.init(text: text) { EmptyView() }
    }
}

/// Põe lado a lado o que couber e continua na linha de baixo: com o texto grande, os botões não caberiam em uma só.
struct Flow: Layout {
    let spacing: CGFloat

    func sizeThatFits(proposal: ProposedViewSize, subviews: Subviews, cache: inout ()) -> CGSize {
        let rows = arrange(subviews, within: proposal.width ?? .infinity)
        return CGSize(width: rows.map(\.width).max() ?? 0, height: rows.last.map { $0.y + $0.height } ?? 0)
    }

    func placeSubviews(in bounds: CGRect, proposal: ProposedViewSize, subviews: Subviews, cache: inout ()) {
        for row in arrange(subviews, within: bounds.width) {
            var x = bounds.minX
            for (index, size) in row.items {
                subviews[index].place(at: CGPoint(x: x, y: bounds.minY + row.y), proposal: ProposedViewSize(size))
                x += size.width + spacing
            }
        }
    }

    private struct Line {
        var items: [(index: Int, size: CGSize)] = []
        var y: CGFloat = 0
        var width: CGFloat = 0
        var height: CGFloat = 0
    }

    private func arrange(_ subviews: Subviews, within limit: CGFloat) -> [Line] {
        var rows: [Line] = []
        for index in subviews.indices {
            let size = subviews[index].sizeThatFits(ProposedViewSize(width: limit, height: nil))
            if let last = rows.last, last.width + spacing + size.width <= limit {
                rows[rows.count - 1].items.append((index, size))
                rows[rows.count - 1].width += spacing + size.width
                rows[rows.count - 1].height = max(last.height, size.height)
            } else {
                let y = rows.last.map { $0.y + $0.height + spacing } ?? 0
                rows.append(Line(items: [(index, size)], y: y, width: size.width, height: size.height))
            }
        }
        return rows
    }
}
