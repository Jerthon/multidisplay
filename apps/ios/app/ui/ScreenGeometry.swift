import UIKit

/// Maior tamanho com a proporção de `content` que cabe em `area`. Sem conteúdo, ocupa tudo.
func fit(_ content: PixelSize, in area: PixelSize) -> PixelSize {
    guard content.valid, area.valid else { return area }
    let scale = min(Double(area.width) / Double(content.width), Double(area.height) / Double(content.height))
    return PixelSize(
        width: Int((Double(content.width) * scale).rounded()),
        height: Int((Double(content.height) * scale).rounded())
    )
}

/// O que a imagem deixa livre em volta. No iPhone sem botão, o recorte da câmera a cobriria e, em pé, a barra de início
/// também. No iPad e nos iPhones com botão, ela ocupa a tela toda.
func pictureInsets(_ safe: UIEdgeInsets, phone: Bool) -> UIEdgeInsets {
    guard phone else { return .zero }
    if safe.left > 0 || safe.right > 0 { return UIEdgeInsets(top: 0, left: safe.left, bottom: 0, right: safe.right) }
    if safe.bottom > 0 { return UIEdgeInsets(top: safe.top, left: 0, bottom: safe.bottom, right: 0) }
    return .zero
}

extension UIWindow {
    /// Onde a imagem do computador pode aparecer.
    var pictureArea: CGRect {
        bounds.inset(by: pictureInsets(safeAreaInsets, phone: traitCollection.userInterfaceIdiom == .phone))
    }

    /// Quantos pixels da tela cabem em um ponto do iOS.
    var pixelScale: CGFloat { windowScene?.screen.nativeScale ?? 1 }
}
