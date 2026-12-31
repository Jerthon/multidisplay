import SwiftUI

/// Cores da marca MultiDisplay, tiradas do logotipo. As mesmas do Android e da janela do computador.
struct Palette {
    let window: Color
    let surface: Color
    let line: Color
    let text: Color
    let muted: Color
    let accent: Color
    let accentInk: Color
    let danger: Color
    let frame: Color
    let gradientStart: Color
    let gradientEnd: Color

    var gradient: LinearGradient {
        LinearGradient(colors: [gradientStart, gradientEnd], startPoint: .leading, endPoint: .trailing)
    }

    static let light = Palette(
        window: .white,
        surface: Color(rgb: 0xF1F6FC),
        line: Color(rgb: 0xCBD7E6),
        text: navy,
        muted: Color(rgb: 0x4A5C78),
        accent: Color(rgb: 0x0A56E8),
        accentInk: .white,
        danger: Color(rgb: 0xB3261E),
        frame: navy,
        gradientStart: Color(rgb: 0x075BFF),
        gradientEnd: Color(rgb: 0x00C7EA)
    )

    static let dark = Palette(
        window: navy,
        surface: Color(rgb: 0x0D2347),
        line: Color(rgb: 0x2A4675),
        text: Color(rgb: 0xF4F8FF),
        muted: Color(rgb: 0xAFC0DB),
        accent: Color(rgb: 0x5CC0FF),
        accentInk: navy,
        danger: Color(rgb: 0xFF9A8F),
        frame: .white,
        gradientStart: Color(rgb: 0x0085FF),
        gradientEnd: Color(rgb: 0x00E6FB)
    )

    private static let navy = Color(rgb: 0x071938)
}

extension EnvironmentValues {
    /// Acompanha o modo claro ou escuro do trecho da tela em que é lida.
    var palette: Palette { colorScheme == .dark ? .dark : .light }
}

private extension Color {
    init(rgb: UInt32) {
        self.init(
            .sRGB,
            red: Double(rgb >> 16 & 0xFF) / 255,
            green: Double(rgb >> 8 & 0xFF) / 255,
            blue: Double(rgb & 0xFF) / 255
        )
    }
}

/// Tamanhos de letra, que acompanham o tamanho de texto escolhido no aparelho. A Montserrat combina com o desenho das
/// letras do logotipo; o texto corrido usa a fonte do sistema.
extension Font {
    static let heading = Font.custom("Montserrat-Bold", size: 26, relativeTo: .title)
    static let digits = Font.custom("Montserrat-Bold", size: 52, relativeTo: .largeTitle)
    static let subheading = Font.custom("Montserrat-Bold", size: 20, relativeTo: .title3)
    static let rowTitle = Font.callout.weight(.semibold)
    static let reading = Font.callout
    static let detail = Font.subheadline
    static let action = Font.subheadline.weight(.semibold)
}
