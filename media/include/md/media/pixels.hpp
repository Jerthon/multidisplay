// Conversões de imagem para os sistemas em que nenhuma biblioteca as faz: a área de trabalho capturada
// vira o que os codificadores aceitam, e a câmera do aparelho vira a imagem de uma webcam.
#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "md/core/types.hpp"
#include "md/core/viewport.hpp"

namespace md::pixels {

// Quatro bytes por ponto: azul, verde, vermelho e opacidade, como na área de trabalho do Windows.
struct Bgra {
    std::uint8_t* data = nullptr;
    std::size_t stride = 0; // bytes de uma linha à seguinte
    Size size;
};

// NV12: o brilho de cada ponto e, depois, as cores de cada grupo de quatro. Sempre BT.709, com
// níveis de 16 a 235, que é o que o protocolo define. O tamanho é par.
struct Nv12 {
    std::uint8_t* luma = nullptr;
    std::uint8_t* chroma = nullptr;
    std::size_t stride = 0; // o mesmo nos dois planos
    Size size;

    // Imagem guardada em um bloco só, sem folga entre as linhas.
    [[nodiscard]] static Nv12 over(std::span<std::uint8_t> block, Size size);
    [[nodiscard]] static constexpr std::size_t bytes(Size size) {
        return static_cast<std::size_t>(size.width) * static_cast<std::size_t>(size.height) * 3 / 2;
    }
};

// De onde vem um ponto do destino: a posição na origem e quanto pesa o vizinho seguinte, em 256 avos.
struct Sample {
    std::int32_t at = 0;
    std::int32_t weight = 0;
};

// Leva a imagem da tela ao tamanho e ao formato do vídeo. Guarda as contas de uma vez para a outra.
class ScreenConverter {
  public:
    void convert(const Bgra& from, const Nv12& to);
    // O mesmo sem deformar a imagem: o que sobrar do destino fica preto.
    void convertInside(const Bgra& from, const Nv12& to);

  private:
    void prepare(Size from, Size to);
    // Uma linha no tamanho do vídeo: a própria da imagem ou, em outra escala, a escrita em `own`.
    [[nodiscard]] const std::uint8_t* line(const Bgra& from, std::int32_t index, std::uint8_t* own);

    Size from_;
    Size to_;
    std::vector<Sample> columns_;
    std::vector<Sample> lines_;
    std::vector<std::uint8_t> blended_; // duas linhas vizinhas da origem, já misturadas
    std::vector<std::uint8_t> pair_;    // duas linhas do vídeo, ainda como na tela
    std::vector<std::uint8_t> colors_;  // as mesmas, com cada cor em separado
};

// Gira a imagem, ajusta-a ao destino sem deformar e pinta de preto o que sobrar.
void fit(const Nv12& from, Rotation rotation, const Nv12& to);
// O quadro neutro de uma câmera fechada.
void blank(const Nv12& image);

// ---- Ponteiro do mouse ----

// Como os pontos do ponteiro se combinam com a imagem.
enum class PointerKind : std::uint8_t {
    Mask,      // um bit por ponto: primeiro o que manter da imagem, depois o que inverter nela
    Color,     // cores com transparência
    ColorMask, // cores que substituem a imagem ou, onde a opacidade é total, invertem os bits dela
};

// O desenho do ponteiro, como o sistema o entrega.
struct Pointer {
    PointerKind kind = PointerKind::Color;
    Size size;
    std::size_t stride = 0;
    std::vector<std::uint8_t> data;
};

// Desenha o ponteiro com o canto superior esquerdo em (x, y). O que passar da borda é cortado.
void draw(const Pointer& pointer, std::int32_t x, std::int32_t y, const Bgra& image);

} // namespace md::pixels
