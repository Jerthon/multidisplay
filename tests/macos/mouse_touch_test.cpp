// O que cada gesto no aparelho faz com o mouse do macOS.
#include <format>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include "md/macos/mouse_touch.hpp"

namespace md {
namespace {

using testing::Contains;
using testing::ElementsAre;
using testing::IsEmpty;

std::string describe(CGEventRef event) {
    const CGPoint at = CGEventGetLocation(event);
    const auto field = [event](CGEventField name) {
        return CGEventGetIntegerValueField(event, name);
    };
    switch (CGEventGetType(event)) {
    case kCGEventMouseMoved: return std::format("vai a {},{}", at.x, at.y);
    case kCGEventLeftMouseDown:
        return std::format("aperta em {},{} ({})", at.x, at.y, field(kCGMouseEventClickState));
    case kCGEventLeftMouseDragged: return std::format("arrasta até {},{}", at.x, at.y);
    case kCGEventLeftMouseUp: return std::format("solta em {},{}", at.x, at.y);
    case kCGEventScrollWheel:
        return std::format("rola {},{}", field(kCGScrollWheelEventPointDeltaAxis2),
                           field(kCGScrollWheelEventPointDeltaAxis1));
    default: return "outra coisa";
    }
}

class MouseTouchTest : public testing::Test {
  protected:
    void SetUp() override {
        ASSERT_FALSE(touch_->ready(TouchPhase::Down)) << "a primeira imagem ainda não veio";
        touch_->hold(MouseTouch::Change::Picture, false);
        ASSERT_TRUE(touch_->ready(TouchPhase::Down));
    }

    // O que aconteceu com o mouse desde a última pergunta.
    std::vector<std::string> done() { return std::exchange(done_, {}); }
    void tap(PointF position) {
        touch_->down(0, position);
        touch_->up(0);
    }
    void startDrag() {
        touch_->down(0, {0.5, 0.25});
        touch_->move(0, {0.5, 0.5});
        done();
    }

    // Uma tela à esquerda da principal e um pouco abaixo do topo dela.
    RectF area_{-1280, 100, 1280, 800};
    ManualClock clock_;
    std::vector<std::string> done_;
    std::unique_ptr<MouseTouch> touch_ = std::make_unique<MouseTouch>(
        [this] { return area_; }, [this](CGEventRef event) { done_.push_back(describe(event)); },
        clock_);
};

TEST_F(MouseTouchTest, UmToqueClicaOndeODedoEncostou) {
    touch_->down(0, {0.5, 0.25});
    EXPECT_THAT(done(), ElementsAre("vai a -640,300"));
    touch_->move(0, {0.502, 0.251}); // o tremor do dedo
    touch_->up(0);
    EXPECT_THAT(done(), ElementsAre("aperta em -640,300 (1)", "solta em -640,300"));
}

TEST_F(MouseTouchTest, DoisToquesSeguidosSaoUmCliqueDuplo) {
    tap({0.5, 0.25});
    done();
    clock_.advance(Millis{300});
    tap({0.5078125, 0.25});
    EXPECT_THAT(done(),
                ElementsAre("vai a -630,300", "aperta em -630,300 (2)", "solta em -630,300"));
}

TEST_F(MouseTouchTest, LongeOuDepoisDeUmTempoOCliqueESimples) {
    tap({0.5, 0.25});
    clock_.advance(Millis{300});
    tap({0.75, 0.25});
    EXPECT_THAT(done(), Contains("aperta em -320,300 (1)"));
    clock_.advance(Millis{1'000});
    tap({0.75, 0.25});
    EXPECT_THAT(done(), Contains("aperta em -320,300 (1)"));
}

TEST_F(MouseTouchTest, ODedoQueAndaArrasta) {
    touch_->down(0, {0.5, 0.25});
    touch_->move(0, {0.5, 0.5});
    touch_->move(0, {0.25, 0.5});
    touch_->up(0);
    EXPECT_THAT(done(),
                ElementsAre("vai a -640,300", "aperta em -640,300 (1)", "arrasta até -640,500",
                            "arrasta até -960,500", "solta em -960,500"));
}

TEST_F(MouseTouchTest, DoisDedosRolamSemClicar) {
    touch_->down(0, {0.25, 0.5});
    touch_->down(1, {0.5, 0.5});
    touch_->frame();
    EXPECT_THAT(done(), ElementsAre("vai a -960,500"));
    touch_->move(0, {0.25, 0.25});
    touch_->move(1, {0.5, 0.25});
    touch_->frame();
    EXPECT_THAT(done(), ElementsAre("rola 0,-200"));
    touch_->move(0, {0.5, 0.25});
    touch_->up(0);
    EXPECT_THAT(done(), ElementsAre("rola 160,0"));
    touch_->move(1, {0.75, 0.75}); // o dedo que sobrou não vira um arraste
    touch_->frame();
    touch_->up(1);
    EXPECT_THAT(done(), IsEmpty());
}

TEST_F(MouseTouchTest, ARolagemLentaNaoSePerde) {
    touch_->down(0, {0.25, 0.5});
    touch_->down(1, {0.5, 0.5});
    done();
    for (int step = 1; step <= 4; ++step) { // 0,625 ponto por vez
        touch_->move(0, {0.25 + step / 2048.0, 0.5});
        touch_->move(1, {0.5 + step / 2048.0, 0.5});
        touch_->frame();
    }
    EXPECT_THAT(done(), ElementsAre("rola 1,0", "rola 1,0"));
}

TEST_F(MouseTouchTest, OSegundoDedoEncerraOArraste) {
    startDrag();
    touch_->down(1, {0.25, 0.5});
    EXPECT_THAT(done(), ElementsAre("solta em -640,500"));
}

TEST_F(MouseTouchTest, UmToqueCanceladoNaoClica) {
    touch_->down(0, {0.5, 0.25});
    touch_->cancel(0);
    EXPECT_THAT(done(), ElementsAre("vai a -640,300"));
    startDrag();
    touch_->cancel(0);
    EXPECT_THAT(done(), ElementsAre("solta em -640,500"));
}

TEST_F(MouseTouchTest, ComATelaMudandoNadaFicaApertado) {
    for (const auto change : {MouseTouch::Change::Picture, MouseTouch::Change::Placement}) {
        startDrag();
        touch_->hold(change, true);
        EXPECT_THAT(done(), ElementsAre("solta em -640,500"));
        EXPECT_FALSE(touch_->ready(TouchPhase::Down));
        EXPECT_TRUE(touch_->ready(TouchPhase::Up));
        touch_->move(0, {0.25, 0.25});
        touch_->up(0);
        tap({0.25, 0.25});
        EXPECT_THAT(done(), IsEmpty());
        touch_->hold(change, false);
        EXPECT_TRUE(touch_->ready(TouchPhase::Down));
    }
}

TEST_F(MouseTouchTest, OBotaoESoltoQuandoOToqueEDesligado) {
    startDrag();
    touch_.reset();
    EXPECT_THAT(done(), ElementsAre("solta em -640,500"));
}

TEST_F(MouseTouchTest, CadaToqueUsaOLugarAtualDaTela) {
    tap({0.5, 0.25});
    done();
    area_ = {1920, 0, 640, 400};
    touch_->down(0, {0.5, 0.25});
    touch_->cancel(0);
    EXPECT_THAT(done(), ElementsAre("vai a 2240,100"));
    area_ = {}; // a tela não existe mais
    tap({0.5, 0.25});
    EXPECT_THAT(done(), IsEmpty());
}

} // namespace
} // namespace md
