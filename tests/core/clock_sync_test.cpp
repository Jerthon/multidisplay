// Alinhamento dos relógios dos dois lados, base de toda medida de atraso.
#include <algorithm>
#include <random>

#include <gtest/gtest.h>

#include "md/core/clock_sync.hpp"

using namespace md;

namespace {

// Simula trocas com fila variável em cada sentido.
void exchange(ClockSync& sync, Micros local, double offset, double drift, std::mt19937& random) {
    std::exponential_distribution<double> jitter(1.0 / 2000.0);
    const auto remote = [&](double at) {
        return Micros{static_cast<Micros::rep>(at * (1.0 + drift) + offset)};
    };
    const double t0 = static_cast<double>(local.count());
    const double t1 = t0 + 1000 + jitter(random);
    const double t2 = t1 + 50;
    const double t3 = t2 + 1000 + jitter(random);
    sync.add(local, remote(t1), remote(t2), Micros{static_cast<Micros::rep>(t3)});
}

} // namespace

TEST(ClockSync, EncontraADiferencaApesarDoRuido) {
    std::mt19937 random(1);
    ClockSync sync;
    EXPECT_FALSE(sync.toLocal(Micros{0}));
    constexpr double kOffset = 5e9;
    for (int i = 0; i < 50; ++i) exchange(sync, Micros{i * 200'000}, kOffset, 0, random);
    const auto local = sync.toLocal(Micros{static_cast<Micros::rep>(kOffset + 9'000'000)});
    ASSERT_TRUE(local);
    EXPECT_NEAR(static_cast<double>(local->count()), 9'000'000.0, 1000.0);
    EXPECT_GE(sync.rtt(), Micros{2000});
    EXPECT_LT(sync.rtt(), Micros{4000});
}

TEST(ClockSync, CorrigeADerivaAoLongoDoTempo) {
    std::mt19937 random(2);
    ClockSync sync;
    constexpr double kDrift = 80e-6;
    for (int i = 0; i < 400; ++i) exchange(sync, Micros{i * 200'000}, -3e9, kDrift, random);
    EXPECT_NEAR(sync.driftPpm(), 80.0, 25.0);
    const double at = 85e6;
    const auto local = sync.toLocal(Micros{static_cast<Micros::rep>(at * (1 + kDrift) - 3e9)});
    ASSERT_TRUE(local);
    EXPECT_NEAR(static_cast<double>(local->count()), at, 1500.0);
}

TEST(ClockSync, IgnoraAmostrasImpossiveis) {
    ClockSync sync;
    sync.add(Micros{100}, Micros{500}, Micros{400}, Micros{200}); // respondeu antes de receber
    sync.add(Micros{300}, Micros{0}, Micros{0}, Micros{200});     // voltou antes de sair
    EXPECT_FALSE(sync.ready());
}

namespace {

// Entrega em ordem, como a rede faz: quem sai atrás de um pacote atrasado chega junto com ele.
class QueueDelay : public testing::Test {
  protected:
    void pass(int frames, Micros interval, Micros queue) {
        for (int i = 0; i < frames; ++i, sent += interval) {
            arrived = std::max(arrived, sent + kApart + queue);
            estimator.add(sent, arrived);
            worst = std::max(worst, estimator.current(arrived));
        }
    }
    static constexpr Micros kApart{777'000'000}; // relógios que nunca se viram
    QueueDelayEstimator estimator;
    Micros sent{0};
    Micros arrived{0};
    Micros worst{0};
};

} // namespace

TEST_F(QueueDelay, MedeAFilaSemRelogiosAlinhados) {
    pass(60, Micros{16'667}, Micros{0});
    EXPECT_EQ(worst, Micros{0});
    pass(10, Micros{16'667}, Micros{50'000});
    EXPECT_EQ(estimator.current(arrived), Micros{50'000});
}

TEST_F(QueueDelay, FilaQueSeFoiSomeDaMedidaNoPrimeiroQuadro) {
    pass(60, Micros{16'667}, Micros{0});
    pass(30, Micros{16'667}, Micros{200'000});
    ASSERT_EQ(estimator.current(arrived), Micros{200'000});
    sent += Micros{300'000};
    pass(1, Micros{0}, Micros{0});
    EXPECT_EQ(estimator.current(arrived), Micros{0});
}

TEST_F(QueueDelay, SolucoQueSeDesfazNaoEFila) {
    pass(60, Micros{16'667}, Micros{0});
    // A rede sem fio para por 95 ms e depois entrega de uma vez tudo o que esperava.
    pass(1, Micros{16'667}, Micros{95'000});
    pass(20, Micros{16'667}, Micros{0});
    EXPECT_EQ(estimator.current(arrived), Micros{0});
}

TEST_F(QueueDelay, TelaParadaNaoGuardaMedidaVelha) {
    pass(60, Micros{16'667}, Micros{0});
    pass(10, Micros{16'667}, Micros{100'000});
    EXPECT_EQ(estimator.current(arrived + Micros{400'000}), Micros{100'000});
    EXPECT_EQ(estimator.current(arrived + Micros{600'000}), Micros{0});
}
