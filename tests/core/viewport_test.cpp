// Geometria: margens, rotação, saídas em qualquer posição e escolha do tamanho da tela.
#include <cmath>
#include <limits>

#include <gtest/gtest.h>

#include "md/core/viewport.hpp"

using namespace md;

TEST(Viewport, IgnoraMargensECentraliza) {
    // Vídeo 16:9 em painel 16:10: sobram faixas em cima e embaixo.
    const Viewport viewport({1920, 1080}, {1920, 1200});
    EXPECT_EQ(viewport.contentRect(), (RectF{0, 60, 1920, 1080}));
    EXPECT_FALSE(viewport.toContent({960, 30}));
    EXPECT_FALSE(viewport.toContent({960, 1145}));
    const auto center = viewport.toContent({960, 600});
    ASSERT_TRUE(center);
    EXPECT_NEAR(center->x, 0.5, 1e-9);
    EXPECT_NEAR(center->y, 0.5, 1e-9);
}

TEST(Viewport, DesfazCadaRotacaoDaExibicao) {
    // O canto superior esquerdo do conteúdo aparece em um canto diferente a cada rotação.
    struct Case {
        Rotation rotation{};
        Size view;
        PointF shown;
    };
    for (const Case& c :
         {Case{Rotation::None, {1000, 500}, {1, 1}}, Case{Rotation::Quarter, {500, 1000}, {499, 1}},
          Case{Rotation::Half, {1000, 500}, {999, 499}},
          Case{Rotation::ThreeQuarters, {500, 1000}, {1, 999}}}) {
        const auto point = Viewport({1000, 500}, c.view, c.rotation).toContent(c.shown);
        ASSERT_TRUE(point);
        EXPECT_NEAR(point->x, 0.0, 0.003);
        EXPECT_NEAR(point->y, 0.0, 0.003);
    }
}

TEST(Viewport, SaidaComOrigemNegativaNuncaVazaParaATelaVizinha) {
    const RectF region{-1920, -200, 1920, 1080};
    EXPECT_EQ(toOutput({0, 0}, region), (PointF{-1920, -200}));
    const auto corner = toOutput({1.0, 1.0}, region);
    ASSERT_TRUE(corner);
    EXPECT_TRUE(region.contains(*corner));
    EXPECT_LT(corner->x, 0.0);
}

TEST(Viewport, RejeitaCoordenadasInvalidas) {
    const RectF region{0, 0, 100, 100};
    EXPECT_FALSE(toOutput({1.01, 0.5}, region));
    EXPECT_FALSE(toOutput({-0.01, 0.5}, region));
    EXPECT_FALSE(toOutput({std::numeric_limits<double>::quiet_NaN(), 0.5}, region));
    EXPECT_FALSE(toOutput({0.5, 0.5}, RectF{}));
}

TEST(Viewport, ToqueNaTelaRepetidaDescontaAsMargens) {
    const RectF notebook{0, 0, 1920, 1080};
    // O aparelho é mais largo: sobram 240 pontos de cada lado.
    const RectF wide = regionAround(notebook, {2400, 1080});
    EXPECT_EQ(wide, (RectF{-240, 0, 2400, 1080}));
    EXPECT_EQ(toOutput({0.5, 0.5}, wide), (PointF{960, 540}));
    EXPECT_FALSE(notebook.contains(*toOutput({0.05, 0.5}, wide))) << "na margem";
    EXPECT_TRUE(notebook.contains(*toOutput({0.11, 0.5}, wide)));
    // Em pé e com outra escala, em uma tela à esquerda da principal.
    const RectF left{-1920, 100, 1920, 1080};
    const RectF tall = regionAround(left, {960, 2000});
    EXPECT_EQ(tall, (RectF{-1920, 100 - 1460, 1920, 4000}));
    // Com as mesmas proporções, nada muda.
    EXPECT_EQ(regionAround(notebook, {1280, 720}), notebook);
}

TEST(Viewport, EscolheTamanhosDaTabelaDoPrd) {
    const Size codec{4096, 2304};
    EXPECT_EQ(chooseDisplaySize({2560, 1600}, codec, 1600), (Size{2560, 1600}));
    EXPECT_EQ(chooseDisplaySize({2560, 1600}, codec, 1200), (Size{1920, 1200}));
    EXPECT_EQ(chooseDisplaySize({2560, 1440}, codec, 1080), (Size{1920, 1080}));
    // Retrato troca os eixos sem distorcer.
    EXPECT_EQ(chooseDisplaySize({1600, 2560}, codec, 1200), (Size{1200, 1920}));
    // Codec limitado a Full HD segura o lado maior.
    EXPECT_EQ(chooseDisplaySize({2400, 1080}, {1920, 1088}, 1080), (Size{1920, 864}));
}

TEST(Viewport, EscalaDeVideoMantemDimensoesPares) {
    const Size video = scaledVideoSize({1366, 768}, 0.75);
    EXPECT_EQ(video.width % 2, 0);
    EXPECT_EQ(video.height % 2, 0);
    EXPECT_NEAR(static_cast<double>(video.width) / video.height, 1366.0 / 768.0, 0.01);
}
