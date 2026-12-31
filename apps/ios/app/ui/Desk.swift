import SwiftUI

/// A mesa vista do aparelho: as duas telas do logotipo, afastadas enquanto não há conexão. Ao conectar, a deste
/// aparelho ganha cor e se aproxima da do computador.
struct Desk: View {
    let approaching: Bool
    let computer: String
    let device: String

    @Environment(\.palette) private var palette
    @Environment(\.accessibilityReduceMotion) private var still

    var body: some View {
        GeometryReader { area in
            let unit = min(area.size.width / 30, area.size.height / 12)
            HStack(spacing: unit * (approaching ? 1.8 : 3.2)) {
                screen(computer, unit: unit, frame: AnyShapeStyle(palette.frame))
                    .frame(width: unit * 14, height: unit * 9)
                screen(device, unit: unit, frame: lit)
                    .frame(width: unit * 9.5, height: unit * 6.5)
            }
            .frame(width: area.size.width, height: area.size.height)
            .animation(still ? nil : .easeInOut(duration: 0.42), value: approaching)
        }
        // O desenho repete o que o texto da tela já diz; o VoiceOver não precisa dele.
        .accessibilityHidden(true)
    }

    private var lit: AnyShapeStyle {
        approaching ? AnyShapeStyle(palette.gradient) : AnyShapeStyle(palette.line)
    }

    /// Uma das telas do desenho, com o nome no centro. Traço e canto têm a proporção do logotipo.
    private func screen(_ label: String, unit: CGFloat, frame: AnyShapeStyle) -> some View {
        RoundedRectangle(cornerRadius: unit * 1.41)
            .strokeBorder(frame, lineWidth: unit * 0.62)
            .overlay {
                Text(label)
                    .font(.detail)
                    .foregroundColor(palette.text)
                    .multilineTextAlignment(.center)
                    .lineLimit(2)
                    .minimumScaleFactor(0.6)
                    .padding(unit * 0.62 + 6)
            }
    }
}
