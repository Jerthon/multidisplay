// Ordem, instante e cancelamento de tarefas, nos dois executores.
#include <algorithm>
#include <atomic>
#include <future>
#include <memory>
#include <vector>

#include <gtest/gtest.h>

#include "md/core/executor.hpp"

using namespace md;

// Um relógio de parede passaria do maior instante que o protocolo aceita, e a sessão cairia.
TEST(SteadyClock, ContaDesdeQueOComputadorLigou) {
    const Micros now = SteadyClock::instance().now();
    EXPECT_GT(now, Micros{0});
    EXPECT_LT(static_cast<std::uint64_t>(now.count()), kMaxTimestampUs);
}

TEST(ManualExecutor, DisparaTemporizadoresNaOrdemENoInstanteCerto) {
    ManualExecutor executor;
    const Micros start = executor.clock().now();
    std::vector<std::pair<int, Micros>> fired;
    executor.postAfter(Micros{200}, [&] { fired.emplace_back(2, executor.clock().now()); });
    executor.postAfter(Micros{100}, [&] {
        fired.emplace_back(1, executor.clock().now());
        executor.postAfter(Micros{50}, [&] { fired.emplace_back(3, executor.clock().now()); });
    });
    executor.advance(Micros{1000});
    ASSERT_EQ(fired.size(), 3U);
    EXPECT_EQ(fired[0], std::pair(1, start + Micros{100}));
    EXPECT_EQ(fired[1], std::pair(3, start + Micros{150}));
    EXPECT_EQ(fired[2], std::pair(2, start + Micros{200}));
    EXPECT_EQ(executor.clock().now(), start + Micros{1000});
}

TEST(ThreadExecutor, PreservaAOrdemDasTarefas) {
    std::vector<int> order;
    std::promise<void> done;
    {
        ThreadExecutor executor("teste");
        for (int i = 0; i < 100; ++i) executor.post([&order, i] { order.push_back(i); });
        executor.post([&] { done.set_value(); });
        done.get_future().wait();
    }
    ASSERT_EQ(order.size(), 100U);
    EXPECT_TRUE(std::ranges::is_sorted(order));
}

TEST(ThreadExecutor, CancelarImpedeAteOTemporizadorJaVencido) {
    ThreadExecutor executor("teste");
    std::atomic<bool> fired{false};
    std::promise<void> done;
    executor.post([&] {
        const auto id = executor.postAfter(Micros{1}, [&] { fired = true; });
        // O prazo vence enquanto esta tarefa ocupa a thread; cancelar ainda precisa valer.
        std::this_thread::sleep_for(Millis{5});
        executor.cancel(id);
        executor.postAfter(Micros{5000}, [&] { done.set_value(); });
    });
    done.get_future().wait();
    EXPECT_FALSE(fired);
}

// Sem isto, encerrar um programa ficaria esperando por uma resposta que não vem.
TEST(ThreadExecutor, EncerrarAvisaQuemEsperaPorUmaTarefaPendente) {
    ThreadExecutor executor("teste");
    auto promised = std::make_shared<std::promise<void>>();
    auto answer = promised->get_future();
    executor.postAfter(Micros{60'000'000}, [held = std::move(promised)] { held->set_value(); });
    executor.stop();
    ASSERT_EQ(answer.wait_for(Millis{5'000}), std::future_status::ready);
    EXPECT_THROW(answer.get(), std::future_error);
    EXPECT_EQ(executor.postAfter(Micros{0}, [] {}), 0U);
}
