// Conversões de imagem usadas onde nenhuma biblioteca as faz.
#include <array>
#include <cstdint>
#include <vector>

#include <gtest/gtest.h>

#include "md/media/pixels.hpp"

using namespace md;
using pixels::Bgra;
using pixels::Nv12;

namespace {

// Uma cor na tela, na ordem em que a memória a guarda.
struct Color {
    std::uint8_t blue = 0;
    std::uint8_t green = 0;
    std::uint8_t red = 0;
};
constexpr Color kWhite{255, 255, 255};
constexpr Color kBlack{0, 0, 0};

// Imagem da tela com folga no fim de cada linha, como a que a placa de vídeo entrega.
struct Screen {
    explicit Screen(Size size)
        : view{nullptr, static_cast<std::size_t>(size.width) * 4 + 20, size},
          bytes(view.stride * static_cast<std::size_t>(size.height), 0xEE) {
        view.data = bytes.data();
    }
    std::uint8_t* at(int x, int y) {
        return view.data + static_cast<std::size_t>(y) * view.stride +
               static_cast<std::size_t>(x) * 4;
    }
    void set(int x, int y, Color color) {
        std::uint8_t* point = at(x, y);
        point[0] = color.blue;
        point[1] = color.green;
        point[2] = color.red;
        point[3] = 255;
    }
    void paint(Color color) {
        for (int y = 0; y < view.size.height; ++y) {
            for (int x = 0; x < view.size.width; ++x) set(x, y, color);
        }
    }
    [[nodiscard]] std::vector<int> colorAt(int x, int y) {
        const std::uint8_t* point = at(x, y);
        return {point[0], point[1], point[2]};
    }

    Bgra view;
    std::vector<std::uint8_t> bytes;
};

struct Video {
    explicit Video(Size size) : bytes(Nv12::bytes(size), 0xEE), view(Nv12::over(bytes, size)) {}
    [[nodiscard]] int luma(int x, int y) const {
        return view.luma[static_cast<std::size_t>(y) * view.stride + static_cast<std::size_t>(x)];
    }
    // As duas cores do grupo a que o ponto pertence.
    [[nodiscard]] std::array<int, 2> chroma(int x, int y) const {
        const std::uint8_t* line = view.chroma + static_cast<std::size_t>(y / 2) * view.stride;
        const auto pair = static_cast<std::size_t>(x / 2) * 2;
        return {line[pair], line[pair + 1]};
    }

    std::vector<std::uint8_t> bytes;
    Nv12 view;
};

Video converted(Screen& screen, Size size) {
    Video video(size);
    pixels::ScreenConverter().convert(screen.view, video.view);
    return video;
}

} // namespace

// Valores da norma BT.709 com níveis limitados.
TEST(Imagem, CoresDaTelaSeguemANorma) {
    struct Case {
        Color color;
        int luma = 0;
        int blue = 0;
        int red = 0;
    };
    for (const Case& expected :
         {Case{kWhite, 235, 128, 128}, Case{kBlack, 16, 128, 128}, Case{{0, 0, 255}, 63, 102, 240},
          Case{{0, 255, 0}, 173, 42, 26}, Case{{255, 0, 0}, 32, 240, 118},
          Case{{128, 128, 128}, 126, 128, 128}}) {
        Screen screen({16, 8});
        screen.paint(expected.color);
        const Video video = converted(screen, {16, 8});
        for (const int x : {0, 7, 15}) {
            EXPECT_NEAR(video.luma(x, 5), expected.luma, 1);
            EXPECT_NEAR(video.chroma(x, 5)[0], expected.blue, 1);
            EXPECT_NEAR(video.chroma(x, 5)[1], expected.red, 1);
        }
    }
}

// Um cinza com qualquer tom de cor saltaria aos olhos em uma janela de texto.
TEST(Imagem, NenhumCinzaGanhaCor) {
    for (int level = 0; level < 256; ++level) {
        Screen screen({2, 2});
        const auto gray = static_cast<std::uint8_t>(level);
        screen.paint({gray, gray, gray});
        const Video video = converted(screen, {2, 2});
        EXPECT_EQ(video.chroma(0, 0), (std::array{128, 128})) << level;
    }
}

TEST(Imagem, SemEscalaCadaPontoFicaNoLugar) {
    Screen screen({64, 34});
    screen.paint(kBlack);
    screen.set(0, 0, kWhite);
    screen.set(63, 33, kWhite);
    screen.set(17, 20, kWhite);
    const Video video = converted(screen, {64, 34});
    int bright = 0;
    for (int y = 0; y < 34; ++y) {
        for (int x = 0; x < 64; ++x) bright += video.luma(x, y) == 235 ? 1 : 0;
    }
    EXPECT_EQ(bright, 3);
    EXPECT_EQ(video.luma(0, 0), 235);
    EXPECT_EQ(video.luma(63, 33), 235);
    EXPECT_EQ(video.luma(17, 20), 235);
}

TEST(Imagem, MetadeDoTamanhoMisturaOsVizinhos) {
    Screen screen({32, 16});
    for (int y = 0; y < 16; ++y) {
        for (int x = 0; x < 32; ++x) screen.set(x, y, x % 2 == 0 ? kWhite : kBlack);
    }
    const Video video = converted(screen, {16, 8});
    for (int x = 0; x < 16; ++x) EXPECT_NEAR(video.luma(x, 3), 126, 1);
}

// A mesma instância atende à tela inteira e a todos os degraus de qualidade.
TEST(Imagem, TrocaDeEscalaNaoDeixaRestos) {
    pixels::ScreenConverter converter;
    Screen screen({1280, 800});
    screen.paint({40, 90, 200});
    Screen expected({2, 2});
    expected.paint({40, 90, 200});
    const Video reference = converted(expected, {2, 2});
    for (const Size size :
         {Size{1280, 800}, Size{960, 600}, Size{640, 400}, Size{1280, 800}, Size{902, 564}}) {
        Video video(size);
        converter.convert(screen.view, video.view);
        for (const int x : {0, size.width / 2, size.width - 1}) {
            for (const int y : {0, size.height / 2, size.height - 1}) {
                EXPECT_EQ(video.luma(x, y), reference.luma(0, 0));
                EXPECT_EQ(video.chroma(x, y), reference.chroma(0, 0));
            }
        }
    }
}

// Quatro cantos de brilhos diferentes dizem para onde cada um foi.
TEST(Imagem, CameraGiraNoSentidoDoRelogio) {
    Video camera({64, 32});
    for (int y = 0; y < 32; ++y) {
        for (int x = 0; x < 64; ++x) {
            const int corner = (y < 16 ? 0 : 2) + (x < 32 ? 0 : 1);
            camera.view.luma[y * 64 + x] = static_cast<std::uint8_t>(50 + corner * 50);
        }
        if (y % 2 != 0) continue;
        for (int x = 0; x < 64; ++x) camera.view.chroma[y / 2 * 64 + x] = x % 2 == 0 ? 90 : 170;
    }
    const auto corners = [](const Video& video) {
        const Size size = video.view.size;
        return std::array{video.luma(1, 1), video.luma(size.width - 2, 1),
                          video.luma(1, size.height - 2),
                          video.luma(size.width - 2, size.height - 2)};
    };
    const auto turned = [&](Rotation rotation, Size size) {
        Video video(size);
        pixels::fit(camera.view, rotation, video.view);
        EXPECT_EQ(video.chroma(size.width / 2, size.height / 2), (std::array{90, 170}));
        return corners(video);
    };
    EXPECT_EQ(turned(Rotation::None, {64, 32}), (std::array{50, 100, 150, 200}));
    EXPECT_EQ(turned(Rotation::Quarter, {32, 64}), (std::array{150, 50, 200, 100}));
    EXPECT_EQ(turned(Rotation::Half, {64, 32}), (std::array{200, 150, 100, 50}));
    EXPECT_EQ(turned(Rotation::ThreeQuarters, {32, 64}), (std::array{100, 200, 50, 150}));
}

TEST(Imagem, CameraEmPeGanhaMargensPretas) {
    Video camera({1080, 1920});
    std::ranges::fill(camera.bytes, 200);
    Video webcam({1280, 720});
    pixels::fit(camera.view, Rotation::None, webcam.view);
    // 720 de altura dão 405 de largura, que vira 406 para as cores terem par.
    EXPECT_EQ(webcam.luma(430, 360), 16);
    EXPECT_EQ(webcam.chroma(430, 360), (std::array{128, 128}));
    EXPECT_EQ(webcam.luma(640, 360), 200);
    EXPECT_EQ(webcam.luma(640, 0), 200);
    EXPECT_EQ(webcam.luma(640, 719), 200);
    EXPECT_EQ(webcam.luma(1279, 719), 16);
    // Deitada, a mesma imagem ocupa tudo.
    pixels::fit(camera.view, Rotation::Quarter, webcam.view);
    EXPECT_EQ(webcam.luma(0, 0), 200);
    EXPECT_EQ(webcam.luma(1279, 719), 200);
}

TEST(Imagem, TelaRepetidaGanhaMargensEmVezDeDeformar) {
    Screen notebook({1920, 1080});
    notebook.paint(kWhite);
    Video phone({2400, 1080});
    pixels::ScreenConverter converter;
    converter.convertInside(notebook.view, phone.view);
    EXPECT_EQ(phone.luma(0, 540), 16);
    EXPECT_EQ(phone.luma(239, 540), 16);
    EXPECT_EQ(phone.luma(240, 0), 235);
    EXPECT_EQ(phone.luma(2159, 1079), 235);
    EXPECT_EQ(phone.luma(2160, 540), 16);
    EXPECT_EQ(phone.chroma(100, 100), (std::array{128, 128}));
    // Em pé, as margens ficam em cima e embaixo.
    Video upright({1080, 2400});
    converter.convertInside(notebook.view, upright.view);
    EXPECT_EQ(upright.luma(540, 0), 16);
    EXPECT_EQ(upright.luma(540, 1200), 235);
    EXPECT_EQ(upright.luma(0, 1200), 235);
    EXPECT_EQ(upright.luma(540, 2399), 16);
    // Com as mesmas proporções, a imagem ocupa tudo.
    Video same({1280, 720});
    converter.convertInside(notebook.view, same.view);
    EXPECT_EQ(same.luma(0, 0), 235);
    EXPECT_EQ(same.luma(1279, 719), 235);
}

TEST(Imagem, CameraFechadaTemUmaCorSo) {
    Video webcam({1280, 720});
    pixels::blank(webcam.view);
    EXPECT_EQ(webcam.luma(0, 0), webcam.luma(1279, 719));
    EXPECT_EQ(webcam.chroma(0, 0), webcam.chroma(1279, 719));
}

TEST(Imagem, PonteiroColoridoRespeitaATransparencia) {
    Screen screen({8, 8});
    screen.paint({100, 100, 100});
    const pixels::Pointer pointer{
        pixels::PointerKind::Color, {2, 1}, 8, {200, 0, 50, 255, 200, 0, 50, 0}};
    pixels::draw(pointer, 3, 4, screen.view);
    EXPECT_EQ(screen.colorAt(3, 4), (std::vector<int>{200, 0, 50}));
    EXPECT_EQ(screen.colorAt(4, 4), (std::vector<int>{100, 100, 100}));
}

// O cursor de texto inverte o que está embaixo, para aparecer em qualquer fundo.
TEST(Imagem, PonteiroDeDuasMascarasInverteAImagem) {
    Screen screen({8, 8});
    screen.paint({10, 20, 30});
    // Da esquerda para a direita: preto, branco, transparente e invertido.
    const pixels::Pointer pointer{pixels::PointerKind::Mask, {4, 2}, 1, {0b0011'0000, 0b0101'0000}};
    pixels::draw(pointer, 0, 0, screen.view);
    EXPECT_EQ(screen.colorAt(0, 0), (std::vector<int>{0, 0, 0}));
    EXPECT_EQ(screen.colorAt(1, 0), (std::vector<int>{255, 255, 255}));
    EXPECT_EQ(screen.colorAt(2, 0), (std::vector<int>{10, 20, 30}));
    EXPECT_EQ(screen.colorAt(3, 0), (std::vector<int>{245, 235, 225}));
    EXPECT_EQ(screen.colorAt(0, 1), (std::vector<int>{10, 20, 30}));
}

TEST(Imagem, PonteiroDeCoresPodeInverterAImagem) {
    Screen screen({4, 4});
    screen.paint({10, 20, 30});
    const pixels::Pointer pointer{
        pixels::PointerKind::ColorMask, {2, 1}, 8, {1, 2, 3, 0, 255, 0, 255, 255}};
    pixels::draw(pointer, 0, 0, screen.view);
    EXPECT_EQ(screen.colorAt(0, 0), (std::vector<int>{1, 2, 3}));
    EXPECT_EQ(screen.colorAt(1, 0), (std::vector<int>{245, 20, 225}));
}

TEST(Imagem, PonteiroCortadoNaBordaNaoEscreveFora) {
    const pixels::Pointer pointer{
        pixels::PointerKind::Color, {4, 4}, 16, std::vector<std::uint8_t>(64, 255)};
    for (const auto& [x, y] :
         {std::pair{-3, -3}, {7, 7}, {-4, 0}, {8, 0}, {0, 100}, {-100, -100}}) {
        Screen screen({8, 8});
        screen.paint(kBlack);
        const std::vector<std::uint8_t> before = screen.bytes;
        pixels::draw(pointer, x, y, screen.view);
        int painted = 0;
        for (int line = 0; line < 8; ++line) {
            for (int column = 0; column < 8; ++column) painted += screen.at(column, line)[0] != 0;
        }
        const bool touches = x > -4 && y > -4 && x < 8 && y < 8;
        EXPECT_EQ(painted, touches ? 1 : 0) << x << ',' << y;
        // A folga no fim das linhas continua intacta.
        for (int line = 0; line < 8; ++line) EXPECT_EQ(screen.at(8, line)[0], 0xEE);
        EXPECT_EQ(screen.bytes == before, !touches);
    }
}
