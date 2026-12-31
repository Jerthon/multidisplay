// Toque do aparelho ao computador: geometria, ordem, perdas e nenhum contato preso.
#include <algorithm>
#include <cmath>
#include <string>
#include <utility>
#include <vector>

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include "md/core/touch.hpp"

using namespace md;
using testing::ElementsAre;
using testing::IsEmpty;

namespace {

// Anota as chamadas em texto curto, para comparar sequências inteiras.
class RecordingInjector final : public TouchInjector {
  public:
    void down(std::uint8_t id, PointF p) override { add("D", id, p); }
    void move(std::uint8_t id, PointF p) override { add("M", id, p); }
    void up(std::uint8_t id) override { log.push_back("U" + std::to_string(id)); }
    void cancel(std::uint8_t id) override { log.push_back("C" + std::to_string(id)); }
    void frame() override { log.emplace_back("|"); }
    [[nodiscard]] bool ready(TouchPhase next) const override {
        return next == TouchPhase::Down ? takesLanding : takesLifting;
    }

    bool takesLanding = true;
    bool takesLifting = true;
    std::vector<std::string> take() { return std::exchange(log, {}); }
    std::vector<std::string> log;

  private:
    void add(const char* kind, std::uint8_t id, PointF p) {
        log.push_back(kind + std::to_string(id) + "@" + std::to_string(std::lround(p.x * 100)) +
                      "," + std::to_string(std::lround(p.y * 100)));
    }
};

class TouchTest : public testing::Test {
  protected:
    TouchTest() : receiver(injector) {
        encoder.setLayout(1, Viewport({1000, 500}, {1000, 600}));
        receiver.setLayout(1);
        receiver.setEnabled(true);
    }

    Bytes sample(std::vector<TouchSample> samples) {
        const auto frame = encoder.encode(samples, 0);
        return frame ? encodeTouch(*frame) : Bytes{};
    }
    bool receive(const Bytes& data, Micros now = Micros{0}) { return receiver.receive(data, now); }

    RecordingInjector injector;
    TouchReceiver receiver;
    TouchEncoder encoder;
};

} // namespace

TEST_F(TouchTest, ToqueArrastoEFim) {
    EXPECT_TRUE(receive(sample({{7, TouchPhase::Down, {500, 300}}})));
    EXPECT_TRUE(receive(sample({{7, TouchPhase::Move, {600, 300}}})));
    EXPECT_TRUE(receive(sample({{7, TouchPhase::Up, {600, 300}}})));
    EXPECT_THAT(injector.take(), ElementsAre("D0@50,50", "|", "M0@60,50", "|", "U0", "|"));
    EXPECT_EQ(receiver.activeContacts(), 0U);
}

TEST_F(TouchTest, DoisDedosSaemNoMesmoQuadro) {
    EXPECT_TRUE(
        receive(sample({{1, TouchPhase::Down, {100, 300}}, {2, TouchPhase::Down, {900, 300}}})));
    EXPECT_THAT(injector.take(), ElementsAre("D0@10,50", "D1@90,50", "|"));
    EXPECT_EQ(receiver.activeContacts(), 2U);
}

TEST_F(TouchTest, ContatoIniciadoNaMargemNuncaVaiParaOPc) {
    EXPECT_THAT(sample({{1, TouchPhase::Down, {500, 10}}}), IsEmpty());
    // Entrar na imagem depois não o torna válido.
    EXPECT_THAT(sample({{1, TouchPhase::Move, {500, 300}}}), IsEmpty());
}

TEST_F(TouchTest, SairDaImagemCancelaOContato) {
    (void)receive(sample({{1, TouchPhase::Down, {500, 300}}}));
    (void)receive(sample({{1, TouchPhase::Move, {500, 10}}}));
    EXPECT_THAT(injector.take(), ElementsAre("D0@50,50", "|", "C0", "|"));
}

TEST_F(TouchTest, MovimentoAtrasadoNaoRessuscitaGestoEncerrado) {
    (void)receive(sample({{1, TouchPhase::Down, {500, 300}}}));
    const Bytes late = sample({{1, TouchPhase::Move, {700, 300}}});
    (void)receive(sample({{1, TouchPhase::Up, {700, 300}}}));
    // O mesmo dedo volta a tocar e só então chega o movimento do gesto anterior.
    (void)receive(sample({{1, TouchPhase::Down, {200, 300}}}));
    injector.take();
    EXPECT_TRUE(receive(late));
    EXPECT_THAT(injector.take(), IsEmpty());
}

TEST_F(TouchTest, MovimentosForaDeOrdemSaoIgnorados) {
    (void)receive(sample({{1, TouchPhase::Down, {100, 300}}}));
    const Bytes first = sample({{1, TouchPhase::Move, {200, 300}}});
    const Bytes second = sample({{1, TouchPhase::Move, {300, 300}}});
    (void)receive(second);
    injector.take();
    (void)receive(first);
    EXPECT_THAT(injector.take(), IsEmpty());
}

TEST_F(TouchTest, FimCorrigePosicaoQuandoOUltimoMovimentoSePerde) {
    (void)receive(sample({{1, TouchPhase::Down, {100, 300}}}));
    (void)sample({{1, TouchPhase::Move, {800, 300}}}); // perdido na rede
    injector.take();
    (void)receive(sample({{1, TouchPhase::Up, {800, 300}}}));
    EXPECT_THAT(injector.take(), ElementsAre("M0@80,50", "U0", "|"));
}

TEST_F(TouchTest, TrocaDeLayoutSoltaContatosEIgnoraEventosAntigos) {
    (void)receive(sample({{1, TouchPhase::Down, {500, 300}}}));
    const Bytes old = sample({{1, TouchPhase::Move, {600, 300}}});
    injector.take();
    receiver.setLayout(2);
    EXPECT_THAT(injector.take(), ElementsAre("C0", "|"));
    EXPECT_TRUE(receive(old));
    EXPECT_THAT(injector.take(), IsEmpty());
}

TEST_F(TouchTest, DesligarCancelaEBloqueia) {
    (void)receive(sample({{1, TouchPhase::Down, {500, 300}}}));
    injector.take();
    receiver.setEnabled(false);
    EXPECT_THAT(injector.take(), ElementsAre("C0", "|"));
    (void)receive(sample({{2, TouchPhase::Down, {500, 300}}}));
    EXPECT_THAT(injector.take(), IsEmpty());
}

TEST_F(TouchTest, ToquesQueChegaramJuntosEsperamOSistema) {
    // Uma pausa da rede entrega de uma vez dois toques inteiros.
    injector.takesLifting = false;
    for (const double x : {200.0, 800.0}) {
        EXPECT_TRUE(receive(sample({{1, TouchPhase::Down, {x, 300}}}), Millis{100}));
        EXPECT_TRUE(receive(sample({{1, TouchPhase::Up, {x, 300}}}), Millis{100}));
    }
    EXPECT_THAT(injector.take(), ElementsAre("D0@20,50", "|"));
    const auto next = receiver.deliver(Millis{101});
    ASSERT_TRUE(next); // alguém precisa voltar a perguntar
    EXPECT_GT(*next, Millis{101});
    EXPECT_THAT(injector.take(), IsEmpty());
    injector.takesLifting = true;
    injector.takesLanding = false;
    EXPECT_TRUE(receiver.deliver(*next));
    EXPECT_THAT(injector.take(), ElementsAre("U0", "|"));
    injector.takesLanding = true;
    EXPECT_EQ(receiver.deliver(Millis{200}), std::nullopt);
    EXPECT_THAT(injector.take(), ElementsAre("D0@80,50", "|", "U0", "|"));
}

TEST_F(TouchTest, SoEsperaQuemOSistemaAindaNaoAceita) {
    injector.takesLifting = false;
    EXPECT_TRUE(receive(sample({{1, TouchPhase::Down, {200, 300}}}), Millis{100}));
    EXPECT_TRUE(receive(sample({{1, TouchPhase::Move, {300, 300}}}), Millis{101}));
    EXPECT_TRUE(receive(sample({{2, TouchPhase::Down, {800, 300}}}), Millis{102}));
    EXPECT_THAT(injector.take(), ElementsAre("D0@20,50", "|", "M0@30,50", "|", "D1@80,50", "|"));
    // O fim de um dedo que este lado já soltou não segura o próximo toque.
    const Bytes late = sample({{1, TouchPhase::Up, {300, 300}}});
    receiver.cancelAll();
    injector.take();
    EXPECT_TRUE(receive(late, Millis{103}));
    EXPECT_TRUE(receive(sample({{3, TouchPhase::Down, {500, 300}}}), Millis{104}));
    EXPECT_THAT(injector.take(), ElementsAre("D0@50,50", "|"));
    EXPECT_EQ(receiver.deliver(Millis{104}), std::nullopt);
}

TEST_F(TouchTest, DesligarDescartaOQueAindaEsperava) {
    injector.takesLifting = false;
    (void)receive(sample({{1, TouchPhase::Down, {200, 300}}}), Millis{100});
    (void)receive(sample({{1, TouchPhase::Up, {200, 300}}}), Millis{100});
    (void)receive(sample({{1, TouchPhase::Down, {800, 300}}}), Millis{100});
    injector.take();
    receiver.setEnabled(false);
    EXPECT_THAT(injector.take(), ElementsAre("C0", "|"));
    EXPECT_EQ(receiver.deliver(Millis{500}), std::nullopt);
    EXPECT_THAT(injector.take(), IsEmpty());
}

TEST_F(TouchTest, ToqueEsperaEnquantoOSistemaTrocaODispositivo) {
    injector.takesLanding = false;
    EXPECT_TRUE(receive(sample({{1, TouchPhase::Down, {200, 300}}}), Millis{100}));
    EXPECT_TRUE(receive(sample({{1, TouchPhase::Move, {300, 300}}}), Millis{110}));
    EXPECT_TRUE(receive(sample({{1, TouchPhase::Up, {300, 300}}}), Millis{120}));
    EXPECT_TRUE(receiver.deliver(Millis{120}));
    EXPECT_THAT(injector.take(), IsEmpty());
    injector.takesLanding = true;
    EXPECT_EQ(receiver.deliver(Millis{125}), std::nullopt);
    EXPECT_THAT(injector.take(), ElementsAre("D0@20,50", "|", "M0@30,50", "|", "U0", "|"));
}

TEST_F(TouchTest, FilaTemLimite) {
    // Um aparelho hostil não ocupa memória sem fim, e o excesso não deixa contato preso.
    injector.takesLifting = false;
    (void)receive(sample({{1, TouchPhase::Down, {200, 300}}}), Millis{100});
    (void)receive(sample({{1, TouchPhase::Up, {200, 300}}}), Millis{100});
    for (int i = 0; i < 1'000; ++i) {
        (void)receive(sample({{1, TouchPhase::Down, {200, 300}}}), Millis{100});
        (void)receive(sample({{1, TouchPhase::Up, {200, 300}}}), Millis{100});
    }
    injector.takesLifting = true;
    injector.take();
    EXPECT_EQ(receiver.deliver(Millis{200}), std::nullopt);
    EXPECT_LE(std::ranges::count(injector.log, "|"), 256);
    EXPECT_EQ(receiver.activeContacts(), 0U);
}

TEST_F(TouchTest, SoMovimentosPodemSePerder) {
    const TouchFrame move{1, 1, 0, {{0, TouchPhase::Move, 1, 0, 0}}};
    const TouchFrame mixed{1, 1, 0, {{0, TouchPhase::Move, 1, 0, 0}, {1, TouchPhase::Up, 1, 0, 0}}};
    EXPECT_TRUE(move.droppable());
    EXPECT_FALSE(mixed.droppable());
}

TEST_F(TouchTest, RejeitaDadosMalformados) {
    const Bytes valid = sample({{1, TouchPhase::Down, {500, 300}}});
    for (std::size_t size = 0; size < valid.size(); ++size) {
        EXPECT_FALSE(decodeTouch(BytesView(valid).first(size))) << size;
    }
    Bytes extra = valid;
    extra.push_back(0);
    EXPECT_FALSE(decodeTouch(extra));
    Bytes badId = valid;
    badId[18] = 200;
    EXPECT_FALSE(decodeTouch(badId));
    Bytes badPhase = valid;
    badPhase[19] = 9;
    EXPECT_FALSE(decodeTouch(badPhase));
}

TEST(TouchPrecision, GradeCompletaFicaDentroDeUmPorCento) {
    // T03: cem pontos por layout, erro máximo de 1% da dimensão em cada eixo.
    for (const Size view : {Size{2560, 1600}, Size{1600, 2560}, Size{2400, 1080}}) {
        const Size display = chooseDisplaySize(view, {1920, 1088}, 1080);
        const Viewport viewport(display, view);
        const RectF region{-1920, 0, static_cast<double>(display.width),
                           static_cast<double>(display.height)};
        for (int i = 0; i < 100; ++i) {
            const double fx = (i % 10 + 0.5) / 10.0;
            const double fy = (i / 10 + 0.5) / 10.0;
            const RectF r = viewport.contentRect();
            const auto content = viewport.toContent({r.x + fx * r.width, r.y + fy * r.height});
            ASSERT_TRUE(content);
            const double x = std::round(content->x * 65535.0) / 65535.0;
            const double y = std::round(content->y * 65535.0) / 65535.0;
            const auto out = toOutput({x, y}, region);
            ASSERT_TRUE(out);
            EXPECT_NEAR(out->x, region.x + fx * region.width, region.width * 0.01);
            EXPECT_NEAR(out->y, region.y + fy * region.height, region.height * 0.01);
        }
    }
}
