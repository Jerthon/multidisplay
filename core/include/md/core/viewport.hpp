// Geometria entre o painel do aparelho, a imagem exibida e a saída virtual do computador.
#pragma once

#include <cstdint>
#include <optional>

#include "md/core/types.hpp"

namespace md {

// Rotação horária aplicada ao vídeo para exibi-lo.
enum class Rotation : std::uint8_t { None, Quarter, Half, ThreeQuarters };

// Converte graus múltiplos de 90. Vazio para qualquer outro valor.
[[nodiscard]] std::optional<Rotation> rotationFromDegrees(int degrees);

// Área em que a imagem aparece, com margens quando a proporção não coincide.
[[nodiscard]] RectF fitInside(Size content, Size container);

// Traduz um ponto da tela do aparelho para a posição relativa dentro da imagem.
class Viewport {
  public:
    Viewport() = default;
    // `video` é o tamanho antes da rotação; `view` é a superfície que o exibe.
    Viewport(Size video, Size view, Rotation rotation = Rotation::None);

    // Posição normalizada em [0, 1). Vazio quando o ponto cai nas margens ou fora da superfície.
    [[nodiscard]] std::optional<PointF> toContent(PointF viewPoint) const;
    [[nodiscard]] RectF contentRect() const { return content_; }

  private:
    RectF content_;
    Rotation rotation_ = Rotation::None;
};

// Leva uma posição normalizada para a região da saída no computador, já validada nos limites.
// A região pode ter origem negativa quando a tela fica à esquerda ou acima da principal.
[[nodiscard]] std::optional<PointF> toOutput(PointF normalized, const RectF& region);

// A região que o painel inteiro cobriria se a imagem de `screen`, mostrada nele com margens, continuasse
// além das bordas dela.
[[nodiscard]] RectF regionAround(const RectF& screen, Size panel);

// Escolhe o tamanho da saída virtual para um painel: preserva a proporção, respeita os tetos do
// codec e usa dimensões pares, exigidas pelo H.264 com cor subamostrada.
[[nodiscard]] Size chooseDisplaySize(Size panel, Size maxDecoder, std::int32_t maxShortSide);

// Aplica a escala de codificação sem tocar na área lógica.
[[nodiscard]] Size scaledVideoSize(Size display, double scale);

} // namespace md
