// Arrumação das telas de vários aparelhos em ambientes simulados, que mexem nelas como os de verdade:
// o KDE põe tudo em fila quando uma se fecha, e o GNOME, também quando uma nasce ou gira.
#include <cmath>
#include <map>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "md/host/desk.hpp"

using namespace md;
using layout::Desktop;
using layout::Output;
using Arrangement = VirtualScreen::Arrangement;

namespace {

constexpr Size kMonitor{1920, 1080};
constexpr Size kTablet{1280, 800};

class FakeDesktop {
  public:
    explicit FakeDesktop(bool gnome) : gnome_(gnome) { plug("DP-1", kMonitor, 0, 0); }

    layout::Environment environment() {
        return {[this] {
                    ++reads;
                    return Desktop{outputs, [](double pixels, double scale) {
                                       return std::ceil(pixels / scale);
                                   }};
                },
                [this](const Desktop& wanted) { return apply(wanted); }, gnome_};
    }
    void plug(const std::string& name, Size size, double x, double y) {
        Output output;
        output.name = name;
        output.pixels = size;
        output.area = {x, y, static_cast<double>(size.width), static_cast<double>(size.height)};
        outputs.push_back(std::move(output));
    }
    void add(const std::string& name, Size size) {
        double right = 0;
        for (const Output& o : outputs) right = std::max(right, o.area.x + o.area.width);
        plug(name, size, right, 0);
        if (!gnome_) return;
        outputs.back().serial = std::to_string(++born_);
        line();
    }
    void resize(const std::string& name, Size size) {
        Output& output = at(name);
        output.pixels = size;
        output.area.width = std::ceil(size.width / output.scale);
        output.area.height = std::ceil(size.height / output.scale);
        if (gnome_) line();
    }
    void remove(const std::string& name) {
        std::erase_if(outputs, [&](const Output& o) { return o.name == name; });
        line();
    }
    [[nodiscard]] bool exists(const std::string& name) const {
        return std::ranges::find(outputs, name, &Output::name) != outputs.end();
    }
    Output& at(const std::string& name) { return *std::ranges::find(outputs, name, &Output::name); }
    [[nodiscard]] PointF place(const std::string& name) {
        const RectF& area = at(name).area;
        return {area.x, area.y};
    }

    std::vector<Output> outputs;
    bool refuses = false;
    int changes = 0;
    int reads = 0;

  private:
    void line() {
        double x = 0;
        for (Output& o : outputs) {
            o.area.x = std::exchange(x, x + o.area.width);
            o.area.y = 0;
        }
    }
    bool apply(const Desktop& wanted) {
        if (refuses) return false;
        double left = 1e9;
        double top = 1e9;
        for (const Output& a : wanted.outputs) {
            left = std::min(left, a.area.x);
            top = std::min(top, a.area.y);
            for (const Output& b : wanted.outputs) {
                const bool apart =
                    a.area.x + a.area.width <= b.area.x || b.area.x + b.area.width <= a.area.x ||
                    a.area.y + a.area.height <= b.area.y || b.area.y + b.area.height <= a.area.y;
                EXPECT_TRUE(&a == &b || apart) << a.name << " sobre " << b.name;
            }
        }
        EXPECT_EQ(left, 0);
        EXPECT_EQ(top, 0);
        ++changes;
        for (const Output& o : wanted.outputs) {
            Output& mine = at(o.name);
            if (o.scaled) mine.scale = o.scale;
            if (o.moved || gnome_) mine.area = o.area;
            mine.area.width = o.area.width;
            mine.area.height = o.area.height;
        }
        return true;
    }

    const bool gnome_;
    int born_ = 0;
};

// Os aparelhos de um ensaio, com a fila da área de trabalho feita pela própria ordem das chamadas.
class DeskTest : public testing::TestWithParam<bool> {
  protected:
    static std::string outputOf(int number) { return "Meta-" + std::to_string(number); }

    void grant(int number, const std::string& output) {
        if (!gnome) desktop.add(output, {1920, 1080});
        desk.join(number,
                  {gnome ? "" : output, [this, number](bool ongoing) { held[number] = ongoing; },
                   [this, number](const Arrangement& a) { news[number].push_back(a); },
                   [this, number] { return closing[number]; }});
        names[number] = output;
    }
    void start(int number, Size size = kTablet) {
        desk.open(number, size, [&] {
            const std::string& name = names[number];
            if (desktop.exists(name)) {
                desktop.resize(name, size);
            } else {
                desktop.add(name, size);
            }
            return true;
        });
    }
    void connect(int number, std::optional<Spot> spot, double scale = 1.0) {
        grant(number, outputOf(number));
        desk.arrange(number, {scale, std::move(spot)});
        start(number);
    }
    void disconnect(int number) {
        desk.leave(number, [&] {
            if (desktop.exists(names[number])) desktop.remove(names[number]);
        });
    }
    PointF place(int number) { return desktop.place(names[number]); }
    const Arrangement& last(int number) { return news[number].back(); }

    const bool gnome = GetParam();
    FakeDesktop desktop{gnome};
    Desk desk{desktop.environment()};
    std::map<int, std::vector<Arrangement>> news;
    std::map<int, std::string> names;
    std::map<int, bool> held;
    std::map<int, bool> closing;
};

Spot atRight() {
    return {Side::Right, Align::Start, 0, "DP-1"};
}
Spot atLeft() {
    return {Side::Left, Align::Start, 0, "DP-1"};
}
Spot below() {
    return {Side::Below, Align::Center, 0, "DP-1"};
}
Spot rightOfFirst() {
    return {Side::Right, Align::Start, 0, "multidisplay:1"};
}

} // namespace

INSTANTIATE_TEST_SUITE_P(Ambientes, DeskTest, testing::Bool(),
                         [](const auto& param) { return param.param ? "GNOME" : "KDE"; });

TEST_P(DeskTest, CadaTelaNasceNoLugarPedidoSemMexerNasOutras) {
    connect(1, atLeft());
    EXPECT_EQ(last(1).settled, (Placement{1.0, atLeft()}));
    EXPECT_EQ(last(1).output, "Meta-1");
    EXPECT_EQ(place(1), (PointF{0, 0}));
    EXPECT_EQ(desktop.place("DP-1"), (PointF{1280, 0}));
    connect(2, below());
    EXPECT_EQ(place(1), (PointF{0, 0}));
    EXPECT_EQ(desktop.place("DP-1"), (PointF{1280, 0}));
    EXPECT_EQ(place(2), (PointF{1600, 1080}));
    EXPECT_EQ(last(1).settled, (Placement{1.0, atLeft()}));
    EXPECT_FALSE(last(1).adjusted);
}

TEST_P(DeskTest, SemLugarEscolhidoElasFicamLadoALado) {
    connect(1, std::nullopt);
    connect(2, std::nullopt);
    EXPECT_EQ(place(1), (PointF{1920, 0}));
    EXPECT_EQ(place(2), (PointF{3200, 0}));
    EXPECT_EQ(last(1).settled->spot, atRight());
    EXPECT_EQ(last(2).settled->spot, rightOfFirst());
}

TEST_P(DeskTest, FecharUmaTapaOVaoEAVoltaRefazOConjunto) {
    connect(1, atRight());
    connect(2, rightOfFirst());
    EXPECT_EQ(place(2), (PointF{3200, 0}));
    disconnect(1);
    EXPECT_EQ(place(2), (PointF{1920, 0}));
    // O pedido continua sendo ficar ao lado da outra, e ela pode ter outro nome na volta.
    EXPECT_EQ(last(2).settled->spot, rightOfFirst());
    EXPECT_EQ(desk.placement(2)->spot, rightOfFirst());
    connect(3, below());
    grant(1, "Meta-4");
    desk.arrange(1, {1.0, atRight()});
    start(1);
    EXPECT_EQ(place(1), (PointF{1920, 0}));
    EXPECT_EQ(place(2), (PointF{3200, 0}));
}

TEST_P(DeskTest, AOrdemDeConexaoNaoMudaAMesa) {
    connect(3, Spot{Side::Below, Align::End, 0, "multidisplay:2"});
    connect(2, rightOfFirst());
    connect(1, atRight());
    EXPECT_EQ(place(1), (PointF{1920, 0}));
    EXPECT_EQ(place(2), (PointF{3200, 0}));
    EXPECT_EQ(place(3), (PointF{3200, 800}));
}

TEST_P(DeskTest, OsMonitoresDaPessoaFicamOndeEstavam) {
    // Um em cima do outro: em fila, a pessoa perderia a arrumação dela.
    desktop.plug("HDMI-1", {1920, 1080}, 0, 1080);
    connect(1, atLeft());
    connect(2, atRight());
    start(1, {800, 1280});
    disconnect(1);
    EXPECT_EQ(desktop.place("DP-1"), (PointF{0, 0}));
    EXPECT_EQ(desktop.place("HDMI-1"), (PointF{0, 1080}));
    EXPECT_EQ(place(2), (PointF{1920, 0}));
}

TEST_P(DeskTest, GirarUmaMantemAsOutrasEncostadas) {
    connect(1, atRight());
    connect(2, rightOfFirst());
    start(1, {800, 1280});
    EXPECT_EQ(place(1), (PointF{1920, 0}));
    EXPECT_EQ(place(2), (PointF{2720, 0}));
    // Começar de novo com o mesmo tamanho não mexe em nada, nem pergunta nada ao ambiente.
    const int reads = desktop.reads;
    start(1, {800, 1280});
    EXPECT_EQ(desktop.reads, reads);
}

TEST_P(DeskTest, MoverUmaNaoArrastaAsOutrasESoMudaQuemPerdeuOApoio) {
    connect(1, atRight());
    connect(2, rightOfFirst());
    desk.arrange(1, {1.0, atLeft()});
    EXPECT_EQ(last(1).settled->spot, atLeft());
    EXPECT_EQ(place(1), (PointF{0, 0}));
    EXPECT_EQ(place(2), (PointF{3200, 0}));
    // A segunda não pediu nada, e o lugar novo dela precisa ser lembrado.
    EXPECT_EQ(last(2).requested.spot, rightOfFirst());
    EXPECT_EQ(last(2).settled->spot, atRight());
    EXPECT_TRUE(last(2).adjusted);
}

TEST_P(DeskTest, TrocarAsDuasDeLugarNaoDeixaUmaDependendoDaOutra) {
    connect(1, atRight());
    connect(2, rightOfFirst());
    desk.arrange(1, {1.0, Spot{Side::Right, Align::Start, 0, "multidisplay:2"}});
    EXPECT_EQ(place(2), (PointF{1920, 0}));
    EXPECT_EQ(place(1), (PointF{3200, 0}));
    const auto first = desk.placement(1);
    const auto second = desk.placement(2);
    disconnect(1);
    disconnect(2);
    connect(1, first->spot);
    connect(2, second->spot);
    EXPECT_EQ(place(2), (PointF{1920, 0}));
    EXPECT_EQ(place(1), (PointF{3200, 0}));
}

TEST_P(DeskTest, AEscalaMudaOTamanhoEAVizinhaAcompanha) {
    connect(1, atRight());
    connect(2, rightOfFirst());
    desk.arrange(1, {2.0, atRight()});
    EXPECT_EQ(desktop.at("Meta-1").scale, 2.0);
    EXPECT_EQ(place(2), (PointF{1920 + 640, 0}));
    EXPECT_FALSE(last(2).adjusted);
}

TEST_P(DeskTest, OQueAPessoaFezNosAjustesDoSistemaVale) {
    connect(1, atRight());
    desktop.at("Meta-1").area = {320, 1080, 1280, 800};
    EXPECT_EQ(desk.placement(1), (Placement{1.0, below()}));
    // Também quando quem percebe é a chegada de outro aparelho.
    desktop.at("Meta-1").area = {1920, 280, 1280, 800};
    connect(2, atLeft());
    EXPECT_EQ(place(1), (PointF{1280 + 1920, 280}));
    EXPECT_EQ(last(1).settled->spot, (Spot{Side::Right, Align::End, 0, "DP-1"}));
    EXPECT_TRUE(last(1).adjusted);
}

TEST_P(DeskTest, OAmbienteFechandoUmaNaoParecePedidoDaPessoa) {
    connect(1, atLeft());
    connect(2, below());
    // O bloqueio do GNOME, ou um clique em parar no indicador do sistema.
    desktop.remove("Meta-1");
    EXPECT_EQ(place(2), (PointF{1920, 0}));
    EXPECT_EQ(desk.placement(2), (Placement{1.0, below()}));
    disconnect(1);
    EXPECT_EQ(place(2), (PointF{320, 1080}));
    EXPECT_FALSE(last(2).adjusted);
}

TEST_P(DeskTest, ONomeReaproveitadoPertenceAoMaisNovo) {
    connect(1, atRight());
    desktop.remove("Meta-1");
    // O ambiente deu à tela do segundo aparelho o nome que era da do primeiro.
    grant(2, "Meta-1");
    desk.arrange(2, {1.0, atLeft()});
    start(2);
    EXPECT_EQ(last(2).output, "Meta-1");
    EXPECT_EQ(place(2), (PointF{0, 0}));
    desk.leave(1, [] {});
    EXPECT_EQ(place(2), (PointF{0, 0}));
}

TEST_P(DeskTest, SemObedienciaElaAvisaEDizOndeFicou) {
    connect(1, atRight());
    desktop.refuses = true;
    desk.arrange(1, {1.0, atLeft()});
    EXPECT_FALSE(last(1).settled);
    EXPECT_EQ(last(1).requested.spot, atLeft());
    EXPECT_EQ(last(1).output, "Meta-1");
    desktop.refuses = false;
    desk.arrange(1, {1.0, atLeft()});
    EXPECT_EQ(last(1).settled->spot, atLeft());
}

TEST_P(DeskTest, OsDedosDeTodasEsperamAMudanca) {
    connect(1, atRight());
    desk.join(
        2, {gnome ? "" : "Meta-2", [](bool) {}, [](const Arrangement&) {}, [] { return false; }});
    bool waited = false;
    desk.open(2, kTablet, [&] {
        waited = held[1];
        return false;
    });
    EXPECT_TRUE(waited);
    EXPECT_FALSE(held[1]);
}

TEST_P(DeskTest, SaindoTodasJuntasNenhumaEArrumadaPorNada) {
    connect(1, atRight());
    connect(2, rightOfFirst());
    closing[1] = closing[2] = true;
    const int changes = desktop.changes;
    disconnect(1);
    disconnect(2);
    EXPECT_EQ(desktop.changes, changes);
    EXPECT_FALSE(desk.placement(2));
}

// No Windows, a pessoa pode duplicar as telas: a do aparelho deixa de ter lugar e depois volta.
TEST_P(DeskTest, RepetindoOutraElaSaiDaMesaEVoltaAoLugarPedido) {
    connect(1, below());
    const PointF home = place(1);
    const std::size_t told = news[1].size();
    desktop.remove(names[1]);
    desk.open(1, kTablet, [] { return false; });
    EXPECT_EQ(news[1].size(), told) << "não há posição a anunciar";
    EXPECT_FALSE(desk.placement(1)) << "nem a guardar";
    desk.arrange(1, {1.0, below()});
    EXPECT_EQ(news[1].size(), told) << "o pedido espera a volta";
    EXPECT_FALSE(held[1]);
    start(1);
    EXPECT_EQ(place(1), home);
    ASSERT_GT(news[1].size(), told);
    EXPECT_TRUE(last(1).settled);
}

TEST(Desk, OndeOAmbienteNaoDeixaNadaEPedido) {
    Desk desk{{}};
    bool opened = false;
    bool closed = false;
    desk.join(1, {"HEADLESS-1", [](bool) { FAIL(); }, [](const Arrangement&) { FAIL(); },
                  [] { return false; }});
    desk.arrange(1, {});
    desk.open(1, kTablet, [&] { return opened = true; });
    EXPECT_FALSE(desk.placement(1));
    desk.leave(1, [&] { closed = true; });
    EXPECT_TRUE(opened && closed);
}
