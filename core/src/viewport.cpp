// Contas entre o dedo no vidro, a imagem exibida e a saída no computador.
#include "md/core/viewport.hpp"

#include <algorithm>
#include <cmath>

namespace md {
namespace {

std::int32_t evenFloor(double value) {
    return std::max(2, static_cast<std::int32_t>(std::floor(value / 2.0)) * 2);
}

} // namespace

std::optional<Rotation> rotationFromDegrees(int degrees) {
    switch (degrees) {
    case 0: return Rotation::None;
    case 90: return Rotation::Quarter;
    case 180: return Rotation::Half;
    case 270: return Rotation::ThreeQuarters;
    default: return std::nullopt;
    }
}

RectF fitInside(Size content, Size container) {
    if (!content.valid() || !container.valid()) return {};
    const double scale = std::min(static_cast<double>(container.width) / content.width,
                                  static_cast<double>(container.height) / content.height);
    const double width = content.width * scale;
    const double height = content.height * scale;
    return {(container.width - width) / 2.0, (container.height - height) / 2.0, width, height};
}

Viewport::Viewport(Size video, Size view, Rotation rotation) : rotation_(rotation) {
    const bool sideways = rotation == Rotation::Quarter || rotation == Rotation::ThreeQuarters;
    content_ = fitInside(sideways ? video.transposed() : video, view);
}

std::optional<PointF> Viewport::toContent(PointF viewPoint) const {
    if (content_.width <= 0 || content_.height <= 0 || !content_.contains(viewPoint)) {
        return std::nullopt;
    }
    const double x = (viewPoint.x - content_.x) / content_.width;
    const double y = (viewPoint.y - content_.y) / content_.height;
    // Desfaz a rotação da exibição para voltar às coordenadas da saída no PC.
    switch (rotation_) {
    case Rotation::None: return PointF{x, y};
    case Rotation::Quarter: return PointF{y, 1.0 - x};
    case Rotation::Half: return PointF{1.0 - x, 1.0 - y};
    case Rotation::ThreeQuarters: return PointF{1.0 - y, x};
    }
    return std::nullopt;
}

std::optional<PointF> toOutput(PointF normalized, const RectF& region) {
    // A comparação também rejeita NaN, que falha em qualquer relação de ordem.
    const bool inside =
        normalized.x >= 0.0 && normalized.x <= 1.0 && normalized.y >= 0.0 && normalized.y <= 1.0;
    if (!inside || region.width <= 0 || region.height <= 0) return std::nullopt;
    // A borda final é exclusiva: 1.0 precisa cair no último pixel, não na tela vizinha.
    constexpr double kEdge = 0.001;
    return PointF{region.x + std::min(normalized.x * region.width, region.width - kEdge),
                  region.y + std::min(normalized.y * region.height, region.height - kEdge)};
}

RectF regionAround(const RectF& screen, Size panel) {
    const Size size{static_cast<std::int32_t>(std::lround(screen.width)),
                    static_cast<std::int32_t>(std::lround(screen.height))};
    const RectF image = fitInside(size, panel);
    if (image.width <= 0 || image.height <= 0) return screen;
    const double scale = screen.width / image.width;
    return {screen.x - image.x * scale, screen.y - image.y * scale, panel.width * scale,
            panel.height * scale};
}

Size chooseDisplaySize(Size panel, Size maxDecoder, std::int32_t maxShortSide) {
    if (!panel.valid()) return {1920, 1080};
    const Size decoder = maxDecoder.valid() ? maxDecoder : Size{1920, 1088};
    // O limite do codec vale nos dois sentidos: a maioria aceita a mesma área em retrato.
    const double longLimit = std::max(decoder.width, decoder.height);
    const double shortLimit =
        std::min<double>(maxShortSide, std::min(decoder.width, decoder.height));
    const double longSide = std::max(panel.width, panel.height);
    const double shortSide = std::min(panel.width, panel.height);
    const double scale = std::min({1.0, longLimit / longSide, shortLimit / shortSide});
    return {evenFloor(panel.width * scale), evenFloor(panel.height * scale)};
}

Size scaledVideoSize(Size display, double scale) {
    const double factor = std::clamp(scale, 0.1, 1.0);
    return {evenFloor(display.width * factor), evenFloor(display.height * factor)};
}

} // namespace md
