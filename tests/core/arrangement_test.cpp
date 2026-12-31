// Encaixe da tela do aparelho: alinhamentos, ímã, vários monitores e setas do teclado.
#include <algorithm>
#include <random>
#include <vector>

#include <gtest/gtest.h>

#include "md/core/arrangement.hpp"

using namespace md;

namespace {

constexpr Size kTablet{1280, 800};

std::vector<Monitor> wide() {
    return {{"DP-2", {0, 0, 3440, 1440}}};
}
// Dois monitores lado a lado, o segundo mais baixo.
std::vector<Monitor> twoMonitors() {
    return {{"DP-1", {0, 0, 1920, 1080}}, {"HDMI-1", {1920, 0, 1280, 1024}}};
}

RectF dragged(double x, double y, Size size = kTablet) {
    return {x, y, static_cast<double>(size.width), static_cast<double>(size.height)};
}

} // namespace

TEST(Arrangement, CadaLadoTemTresAlinhamentos) {
    const auto at = [](Side side, Align align) {
        const RectF area = areaAt({side, align, 0, "DP-2"}, kTablet, wide());
        return PointF{area.x, area.y};
    };
    EXPECT_EQ(at(Side::Right, Align::Start), (PointF{3440, 0}));
    EXPECT_EQ(at(Side::Right, Align::Center), (PointF{3440, 320}));
    EXPECT_EQ(at(Side::Right, Align::End), (PointF{3440, 640}));
    EXPECT_EQ(at(Side::Left, Align::Center), (PointF{-1280, 320}));
    EXPECT_EQ(at(Side::Above, Align::End), (PointF{2160, -800}));
    EXPECT_EQ(at(Side::Below, Align::Center), (PointF{1080, 1440}));
}

TEST(Arrangement, OLugarSobreviveAoGiroEAEscala) {
    const Spot spot{Side::Below, Align::Center, 0, "DP-2"};
    EXPECT_EQ(areaAt(spot, {800, 1280}, wide()), (RectF{1320, 1440, 800, 1280}));
    EXPECT_EQ(areaAt(spot, {640, 400}, wide()), (RectF{1400, 1440, 640, 400}));
}

TEST(Arrangement, PosicaoAjustadaPelosAjustesDoSistemaVoltaIgual) {
    const RectF chosen = dragged(1072, 1440);
    const auto spot = spotOf(chosen, wide());
    ASSERT_TRUE(spot);
    EXPECT_EQ(*spot, (Spot{Side::Below, Align::Center, -8, "DP-2"}));
    EXPECT_EQ(areaAt(*spot, kTablet, wide()), chosen);
}

TEST(Arrangement, FolgaDeUmPontoAindaEContato) {
    EXPECT_EQ(spotOf(dragged(3441, 1), wide()), (Spot{Side::Right, Align::Start, 0, "DP-2"}));
    EXPECT_FALSE(spotOf(dragged(3443, 0), wide()));     // vão
    EXPECT_FALSE(spotOf(dragged(3440, 1440), wide()));  // só a quina
    EXPECT_FALSE(spotOf(dragged(3440, -1000), wide())); // passou do fim da borda
    EXPECT_FALSE(spotOf(dragged(0, 0), {}));
}

TEST(Arrangement, OPonteiroSempreTemPorOndePassar) {
    for (const double shift : {-1e9, 1e9}) {
        for (const Side side : {Side::Right, Side::Left, Side::Above, Side::Below}) {
            const RectF area = areaAt({side, Align::Start, shift, "DP-2"}, kTablet, wide());
            const auto spot = spotOf(area, wide());
            ASSERT_TRUE(spot);
            EXPECT_EQ(spot->side, side);
        }
    }
    // Um oitavo dos 800 pontos da tela menor.
    EXPECT_EQ(areaAt({Side::Right, Align::End, 5000, "DP-2"}, kTablet, wide()).y, 1340);
}

TEST(Arrangement, MonitorDesligadoOuOcupadoDaLugarAoMaisExterno) {
    EXPECT_EQ(areaAt({Side::Right, Align::Start, 0, "eDP-1"}, kTablet, twoMonitors()).x, 3200);
    EXPECT_EQ(areaAt({Side::Right, Align::Start, 0, "DP-1"}, kTablet, twoMonitors()).x, 3200);
    EXPECT_EQ(areaAt({Side::Left, std::nullopt, 0, ""}, kTablet, twoMonitors()).x, -1280);
    // Sem monitor nenhum, ela é a própria área de trabalho.
    EXPECT_EQ(areaAt({Side::Below, Align::End, 40, "DP-1"}, kTablet, {}), dragged(0, 0));
}

TEST(Arrangement, OArrasteFicaColadoEOImaPrende) {
    const auto dropped = [](double x, double y) { return nearestSpot(dragged(x, y), wide(), 120); };
    // Perto do centro, de uma ponta e longe de todos.
    EXPECT_EQ(dropped(1000, 1500), (Spot{Side::Below, Align::Center, 0, "DP-2"}));
    EXPECT_EQ(dropped(90, 1300), (Spot{Side::Below, Align::Start, 0, "DP-2"}));
    EXPECT_EQ(dropped(3600, 700), (Spot{Side::Right, Align::End, 0, "DP-2"}));
    EXPECT_EQ(dropped(500, 1500), (Spot{Side::Below, Align::Start, 500, "DP-2"}));
    // Solta em cima do monitor, vai para a borda mais próxima; longe dele, encosta.
    EXPECT_EQ(dropped(1100, 1000).side, Side::Below);
    EXPECT_EQ(dropped(1100, -100).side, Side::Above);
    EXPECT_EQ(dropped(9000, 330), (Spot{Side::Right, Align::Center, 0, "DP-2"}));
    EXPECT_EQ(areaAt(dropped(9000, 5000), kTablet, wide()), (RectF{3440, 1340, 1280, 800}));
}

TEST(Arrangement, ComTamanhosParecidosOImaEscolheOAlinhamentoMaisProximo) {
    const std::vector<Monitor> laptop{{"eDP-1", {0, 0, 1920, 1080}}};
    const auto align = [&](double y) { return nearestSpot(dragged(1920, y), laptop, 150).align; };
    EXPECT_EQ(align(60), Align::Start);
    EXPECT_EQ(align(100), Align::Center);
    EXPECT_EQ(align(230), Align::End);
}

TEST(Arrangement, OArrasteNuncaTerminaEmCimaDeOutroMonitor) {
    // A borda direita do primeiro está tomada pelo segundo, que é mais baixo.
    const Spot under = nearestSpot(dragged(1500, 1060), twoMonitors(), 0);
    EXPECT_EQ(areaAt(under, kTablet, twoMonitors()), (RectF{1500, 1080, 1280, 800}));
    const Spot corner = nearestSpot(dragged(1890, 1000), twoMonitors(), 0);
    EXPECT_EQ(areaAt(corner, kTablet, twoMonitors()), (RectF{1920, 1024, 1280, 800}));
    // Em L, a tela para rente ao monitor que atrapalha, e o ímã a leva até a quina dos dois.
    const std::vector<Monitor> stairs{{"A", {0, 0, 1920, 1080}}, {"B", {1920, 600, 1920, 1080}}};
    const auto step = [&](double magnet) {
        return areaAt(nearestSpot(dragged(900, 1090), stairs, magnet), kTablet, stairs);
    };
    EXPECT_EQ(step(0), (RectF{640, 1090, 1280, 800}));
    EXPECT_EQ(step(50), (RectF{640, 1080, 1280, 800}));
}

TEST(Arrangement, AsSetasPercorremABordaEAtravessamOMonitor) {
    const auto press = [](Spot from, std::initializer_list<Side> keys) {
        for (const Side key : keys) from = nextSpot(from, kTablet, wide(), key);
        return from;
    };
    const Spot start{Side::Right, Align::Start, 0, "DP-2"};
    EXPECT_EQ(press(start, {Side::Left}), (Spot{Side::Left, Align::Start, 0, "DP-2"}));
    EXPECT_EQ(press(start, {Side::Below}), (Spot{Side::Right, Align::Center, 0, "DP-2"}));
    EXPECT_EQ(press(start, {Side::Below, Side::Below, Side::Below}),
              (Spot{Side::Below, Align::End, 0, "DP-2"}));
    EXPECT_EQ(press(start, {Side::Above}), (Spot{Side::Above, Align::End, 0, "DP-2"}));
    EXPECT_EQ(press(start, {Side::Above, Side::Left, Side::Below}),
              (Spot{Side::Below, Align::Center, 0, "DP-2"}));
    EXPECT_EQ(press(start, {Side::Right}), start); // não há nada mais à direita
}

TEST(Arrangement, AsSetasPassamPorTodosOsMonitores) {
    Spot spot{Side::Below, Align::Start, 0, "DP-1"};
    std::vector<double> stops;
    for (int i = 0; i < 6; ++i) {
        spot = nextSpot(spot, kTablet, twoMonitors(), Side::Right);
        stops.push_back(areaAt(spot, kTablet, twoMonitors()).x);
    }
    EXPECT_TRUE(std::ranges::is_sorted(stops));
    EXPECT_EQ(stops.back(), 3200); // terminou à direita do último
}

// Monitores e telas de tamanhos quaisquer: nenhum lugar sobrepõe, solta ou se perde na ida e volta.
TEST(Arrangement, QualquerCombinacaoRespeitaAsRegras) {
    std::mt19937 random(20261228);
    const auto between = [&](int low, int high) {
        return static_cast<double>(std::uniform_int_distribution(low, high)(random));
    };
    for (int round = 0; round < 3000; ++round) {
        std::vector<Monitor> monitors{{"0", {0, 0, between(300, 4000), between(300, 4000)}}};
        for (int i = 1; i <= round % 3; ++i) {
            const Size size{static_cast<int>(between(300, 4000)),
                            static_cast<int>(between(300, 4000))};
            const RectF free = dragged(between(-6000, 6000), between(-6000, 6000), size);
            monitors.push_back(
                {std::to_string(i), areaAt(nearestSpot(free, monitors, 0), size, monitors)});
        }
        const Size size{static_cast<int>(between(200, 3000)), static_cast<int>(between(200, 3000))};
        const RectF hand = dragged(between(-9000, 9000), between(-9000, 9000), size);
        const RectF area = areaAt(nearestSpot(hand, monitors, between(0, 300)), size, monitors);
        for (const Monitor& other : monitors) {
            const bool apart = area.x + area.width <= other.area.x + 1 ||
                               other.area.x + other.area.width <= area.x + 1 ||
                               area.y + area.height <= other.area.y + 1 ||
                               other.area.y + other.area.height <= area.y + 1;
            ASSERT_TRUE(apart) << round;
        }
        const auto spot = spotOf(area, monitors);
        ASSERT_TRUE(spot) << round;
        const RectF again = areaAt(*spot, size, monitors);
        ASSERT_NEAR(again.x, area.x, 1) << round;
        ASSERT_NEAR(again.y, area.y, 1) << round;
    }
}

// ---- Vários aparelhos ----

namespace {

Guest guest(std::string name, Spot spot, Size size = kTablet) {
    return {std::move(name), std::move(spot), dragged(0, 0, size)};
}
Guest at(std::string name, double x, double y, Size size = kTablet) {
    return {std::move(name), {}, dragged(x, y, size)};
}
RectF areaOf(const std::vector<Guest>& guests, std::string_view name) {
    return std::ranges::find(guests, name, &Guest::name)->area;
}
bool apart(const RectF& a, const RectF& b) {
    return a.x + a.width <= b.x + 1 || b.x + b.width <= a.x + 1 || a.y + a.height <= b.y + 1 ||
           b.y + b.height <= a.y + 1;
}

Spot rightOfMonitor() {
    return {Side::Right, Align::Start, 0, "DP-2"};
}
Spot rightOfFirst() {
    return {Side::Right, Align::Start, 0, "1"};
}

} // namespace

TEST(Arrangement, UmaTelaPodeEncostarEmOutraSejaQualForAOrdem) {
    const std::vector<Guest> asked{guest("1", rightOfMonitor()), guest("2", rightOfFirst()),
                                   guest("3", {Side::Below, Align::End, 0, "2"}, {800, 480})};
    std::vector<int> order{0, 1, 2};
    do {
        std::vector<Guest> guests;
        guests.reserve(order.size());
        for (const int i : order) guests.push_back(asked[static_cast<std::size_t>(i)]);
        arrangeAll(guests, wide());
        EXPECT_EQ(areaOf(guests, "1"), dragged(3440, 0));
        EXPECT_EQ(areaOf(guests, "2"), dragged(4720, 0));
        EXPECT_EQ(areaOf(guests, "3"), dragged(5200, 800, {800, 480}));
    } while (std::ranges::next_permutation(order).found);
}

TEST(Arrangement, SemOVizinhoATelaFechaOVaoEVoltaComEle) {
    std::vector<Guest> alone{guest("2", rightOfFirst())};
    arrangeAll(alone, wide());
    EXPECT_EQ(alone.front().area, dragged(3440, 0));
    EXPECT_EQ(spotsOf(alone, wide()).front(), rightOfMonitor());
    std::vector<Guest> both{alone.front(), guest("1", rightOfMonitor())};
    arrangeAll(both, wide());
    EXPECT_EQ(areaOf(both, "1").x, 3440);
    EXPECT_EQ(areaOf(both, "2").x, 4720);
}

TEST(Arrangement, QuemTemOVizinhoPresenteEscolheAntesDeQuemNaoTem) {
    std::vector<Guest> guests{guest("1", {Side::Right, Align::Start, 0, "9"}),
                              guest("2", rightOfMonitor()), guest("3", {})};
    arrangeAll(guests, wide());
    EXPECT_EQ(areaOf(guests, "2").x, 3440);
    EXPECT_EQ(areaOf(guests, "1").x, 4720);
    EXPECT_EQ(areaOf(guests, "3").x, 6000);
}

TEST(Arrangement, DoisPedidosIguaisFicamLadoALado) {
    std::vector<Guest> guests{guest("1", rightOfMonitor()), guest("2", rightOfMonitor())};
    arrangeAll(guests, wide());
    EXPECT_EQ(areaOf(guests, "2").x, 4720);
    // O segundo passa a ser descrito pelo que de fato aconteceu.
    EXPECT_EQ(spotsOf(guests, wide())[1], rightOfFirst());
}

TEST(Arrangement, MoverUmaSoArrastaQuemPerdeuOApoio) {
    // Monitor, 1 e 2, nesta ordem.
    const auto moved = [](Spot spot, Size size = kTablet) {
        std::vector<Guest> guests{at("1", 3440, 0, size), at("2", 4720, 0)};
        guests[1].spot = rightOfFirst();
        guests[0].spot = std::move(spot);
        arrangeOne(guests, 0, wide());
        return guests;
    };
    // Para o outro lado: a 2 encosta no monitor.
    std::vector<Guest> guests = moved({Side::Left, Align::Center, 0, "DP-2"});
    EXPECT_EQ(areaOf(guests, "1"), dragged(-1280, 320));
    EXPECT_EQ(areaOf(guests, "2"), dragged(3440, 0));
    EXPECT_EQ(spotsOf(guests, wide())[1], rightOfMonitor());
    // Para depois da 2, que passa a ser a do meio.
    guests = moved({Side::Right, Align::Start, 0, "2"});
    EXPECT_EQ(areaOf(guests, "2").x, 3440);
    EXPECT_EQ(areaOf(guests, "1").x, 4720);
    // Um pouco para baixo, ainda entre os dois: a 2 nem se mexe.
    guests = moved({Side::Right, Align::Start, 300, "DP-2"});
    EXPECT_EQ(areaOf(guests, "1").y, 300);
    EXPECT_EQ(areaOf(guests, "2"), dragged(4720, 0));
    EXPECT_EQ(spotsOf(guests, wide())[1], (Spot{Side::Right, Align::Start, -300, "1"}));
}

TEST(Arrangement, DuasTelasNuncaDependemUmaDaOutra) {
    // Encostadas, cada uma pedida em relação à outra.
    std::vector<Guest> guests{guest("1", {Side::Left, Align::Start, 0, "2"}),
                              guest("2", rightOfFirst())};
    guests[0].area = dragged(3440, 0);
    guests[1].area = dragged(4720, 0);
    const auto spots = spotsOf(guests, wide());
    EXPECT_EQ(spots[0], rightOfMonitor());
    EXPECT_EQ(spots[1], rightOfFirst());
    // Longe de tudo, não há o que descrever.
    guests[1].area = dragged(9000, 9000);
    EXPECT_FALSE(spotsOf(guests, wide())[1]);
}

// A 3 também encosta no monitor, mas pediu para ficar embaixo da 2, que ainda espera pela 1.
TEST(Arrangement, QuemEstaOndePediuFicaComAsMesmasPalavras) {
    const Spot belowSecond{Side::Below, Align::End, 0, "2"};
    std::vector<Guest> guests{guest("3", belowSecond), guest("2", rightOfFirst())};
    arrangeAll(guests, wide());
    EXPECT_EQ(spotsOf(guests, wide())[0], belowSecond);
    EXPECT_EQ(spotsOf(guests, wide())[1], rightOfMonitor());
}

// Vários aparelhos em lugares quaisquer: sem sobreposição, sem vão e com ida e volta.
TEST(Arrangement, QualquerConjuntoDeAparelhosRespeitaAsRegras) {
    std::mt19937 random(20261229);
    const auto between = [&](int low, int high) {
        return std::uniform_int_distribution(low, high)(random);
    };
    const auto anySize = [&] { return Size{between(300, 2600), between(300, 2600)}; };
    const auto check = [](const std::vector<Guest>& guests, const std::vector<Monitor>& monitors) {
        for (const Guest& one : guests) {
            for (const Monitor& other : monitors) ASSERT_TRUE(apart(one.area, other.area));
            for (const Guest& other : guests) {
                ASSERT_TRUE(&one == &other || apart(one.area, other.area));
            }
        }
        const auto spots = spotsOf(guests, monitors);
        std::vector<Guest> again = guests;
        for (std::size_t i = 0; i < guests.size(); ++i) {
            ASSERT_TRUE(spots[i]);
            again[i].spot = *spots[i];
            again[i].area = dragged(
                0, 0,
                {static_cast<int>(guests[i].area.width), static_cast<int>(guests[i].area.height)});
        }
        arrangeAll(again, monitors);
        for (std::size_t i = 0; i < guests.size(); ++i) {
            ASSERT_NEAR(again[i].area.x, guests[i].area.x, 1);
            ASSERT_NEAR(again[i].area.y, guests[i].area.y, 1);
        }
    };
    for (int round = 0; round < 3000; ++round) {
        SCOPED_TRACE(round);
        std::vector<Monitor> monitors{{"A", dragged(0, 0, anySize())}};
        if (round % 2 == 1) {
            const RectF hand = dragged(between(-5000, 5000), between(-5000, 5000), anySize());
            const Size size{static_cast<int>(hand.width), static_cast<int>(hand.height)};
            monitors.push_back({"B", areaAt(nearestSpot(hand, monitors, 0), size, monitors)});
        }
        std::vector<Guest> guests;
        for (int i = 1; i <= 2 + round % 3; ++i) {
            // Vizinhos presentes, ausentes, a própria tela ou nenhum.
            const std::vector<std::string> names{"A", "B", "1", "2", "3", "4", ""};
            const Spot spot{static_cast<Side>(between(0, 3)), static_cast<Align>(between(0, 2)),
                            static_cast<double>(between(-900, 900)),
                            names[static_cast<std::size_t>(between(0, 6))]};
            guests.push_back(guest(std::to_string(i), spot, anySize()));
        }
        arrangeAll(guests, monitors);
        ASSERT_NO_FATAL_FAILURE(check(guests, monitors));
        // Agora cada uma fica com a descrição do lugar em que está, como faz quem posiciona.
        const auto spots = spotsOf(guests, monitors);
        for (std::size_t i = 0; i < guests.size(); ++i) guests[i].spot = *spots[i];

        const auto chosen =
            static_cast<std::size_t>(between(0, static_cast<int>(guests.size()) - 1));
        std::vector<Monitor> neighbors = monitors;
        for (std::size_t i = 0; i < guests.size(); ++i) {
            if (i != chosen) neighbors.push_back({guests[i].name, guests[i].area});
        }
        RectF hand = guests[chosen].area;
        hand.x = between(-6000, 6000);
        hand.y = between(-6000, 6000);
        guests[chosen].spot = nearestSpot(hand, neighbors, 40);
        arrangeOne(guests, chosen, monitors);
        ASSERT_NO_FATAL_FAILURE(check(guests, monitors));
    }
}

TEST(Arrangement, NomesVaoEVoltam) {
    for (const Side side : {Side::Right, Side::Left, Side::Above, Side::Below}) {
        EXPECT_EQ(sideFromString(toString(side)), side);
    }
    for (const Align align : {Align::Start, Align::Center, Align::End}) {
        EXPECT_EQ(alignFromString(toString(align)), align);
    }
    EXPECT_FALSE(sideFromString("diagonal"));
    EXPECT_FALSE(alignFromString(""));
}
