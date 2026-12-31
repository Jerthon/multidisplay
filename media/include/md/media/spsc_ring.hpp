// Anel sem travas entre uma thread produtora e uma consumidora. Usado nas fronteiras com as
// threads de áudio em tempo real, onde esperar por uma trava causaria estalos.
#pragma once

#include <algorithm>
#include <atomic>
#include <bit>
#include <cstddef>
#include <span>
#include <type_traits>
#include <vector>

namespace md {

template <class T>
class SpscRing {
    static_assert(std::is_trivially_copyable_v<T>);

  public:
    // A capacidade é arredondada para potência de dois.
    explicit SpscRing(std::size_t capacity)
        : buffer_(std::bit_ceil(std::max<std::size_t>(capacity, 2))), mask_(buffer_.size() - 1) {}

    // Escreve o que couber e devolve quanto escreveu. Só a produtora chama.
    std::size_t write(std::span<const T> items) {
        const std::size_t head = head_.load(std::memory_order_relaxed);
        const std::size_t tail = tail_.load(std::memory_order_acquire);
        const std::size_t count = std::min(items.size(), buffer_.size() - (head - tail));
        for (std::size_t i = 0; i < count; ++i) buffer_[(head + i) & mask_] = items[i];
        head_.store(head + count, std::memory_order_release);
        return count;
    }

    // Lê até encher `out` e devolve quanto leu. Só a consumidora chama.
    std::size_t read(std::span<T> out) {
        const std::size_t tail = tail_.load(std::memory_order_relaxed);
        const std::size_t head = head_.load(std::memory_order_acquire);
        const std::size_t count = std::min(out.size(), head - tail);
        for (std::size_t i = 0; i < count; ++i) out[i] = buffer_[(tail + i) & mask_];
        tail_.store(tail + count, std::memory_order_release);
        return count;
    }

    // Descarta tudo o que está pronto para leitura. Só a consumidora chama.
    void discardAll() {
        tail_.store(head_.load(std::memory_order_acquire), std::memory_order_release);
    }

    [[nodiscard]] std::size_t size() const {
        return head_.load(std::memory_order_acquire) - tail_.load(std::memory_order_acquire);
    }

  private:
    std::vector<T> buffer_;
    std::size_t mask_;
    // Em linhas de cache separadas para as duas threads não disputarem a mesma linha.
    alignas(64) std::atomic<std::size_t> head_{0};
    alignas(64) std::atomic<std::size_t> tail_{0};
};

} // namespace md
