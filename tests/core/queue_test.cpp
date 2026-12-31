// Fila limitada: descarta o mais antigo e acorda quem espera.
#include <thread>

#include <gtest/gtest.h>

#include "md/core/bounded_queue.hpp"

using namespace md;

TEST(DropOldestQueue, DescartaOMaisAntigoQuandoEnche) {
    DropOldestQueue<int> queue(2);
    EXPECT_EQ(queue.push(1), 0U);
    EXPECT_EQ(queue.push(2), 0U);
    EXPECT_EQ(queue.push(3), 1U);
    EXPECT_EQ(queue.tryPop(), 2);
    EXPECT_EQ(queue.tryPop(), 3);
    EXPECT_EQ(queue.tryPop(), std::nullopt);
    EXPECT_EQ(queue.dropped(), 1U);
}

TEST(DropOldestQueue, FecharAcordaQuemEspera) {
    DropOldestQueue<int> queue(1);
    std::thread consumer([&] { EXPECT_EQ(queue.popFor(Micros{10'000'000}), std::nullopt); });
    queue.close();
    consumer.join();
    EXPECT_EQ(queue.push(1), 0U);
    EXPECT_EQ(queue.size(), 0U);
}
