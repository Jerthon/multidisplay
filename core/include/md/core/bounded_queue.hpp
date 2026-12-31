// Fila limitada entre uma thread produtora e uma consumidora de mídia.
#pragma once

#include <condition_variable>
#include <cstdint>
#include <deque>
#include <mutex>
#include <optional>
#include <utility>

#include "md/core/clock.hpp"

namespace md {

// Quando enche, descarta o item mais antigo: em mídia ao vivo, atraso é pior do que perda.
template <class T>
class DropOldestQueue {
  public:
    explicit DropOldestQueue(std::size_t capacity) : capacity_(capacity > 0 ? capacity : 1) {}

    // Devolve quantos itens foram descartados para dar lugar ao novo.
    std::size_t push(T item) {
        std::size_t dropped = 0;
        {
            const std::lock_guard lock(mutex_);
            if (closed_) return 0;
            while (items_.size() >= capacity_) {
                items_.pop_front();
                ++dropped;
            }
            items_.push_back(std::move(item));
            dropped_ += dropped;
        }
        ready_.notify_one();
        return dropped;
    }

    // Espera um item por até `timeout`. Vazio significa tempo esgotado ou fila encerrada.
    std::optional<T> popFor(Micros timeout) {
        std::unique_lock lock(mutex_);
        ready_.wait_for(lock, timeout, [this] { return closed_ || !items_.empty(); });
        return takeLocked();
    }

    std::optional<T> tryPop() {
        const std::lock_guard lock(mutex_);
        return takeLocked();
    }

    // Esvazia sem encerrar. Usado ao desligar um recurso para nada antigo ser entregue depois.
    void clear() {
        const std::lock_guard lock(mutex_);
        items_.clear();
    }

    // Acorda quem espera e recusa novos itens.
    void close() {
        {
            const std::lock_guard lock(mutex_);
            closed_ = true;
            items_.clear();
        }
        ready_.notify_all();
    }

    [[nodiscard]] bool closed() const {
        const std::lock_guard lock(mutex_);
        return closed_;
    }
    [[nodiscard]] std::size_t size() const {
        const std::lock_guard lock(mutex_);
        return items_.size();
    }
    [[nodiscard]] std::uint64_t dropped() const {
        const std::lock_guard lock(mutex_);
        return dropped_;
    }

  private:
    std::optional<T> takeLocked() {
        if (items_.empty()) return std::nullopt;
        std::optional<T> item(std::move(items_.front()));
        items_.pop_front();
        return item;
    }

    const std::size_t capacity_;
    mutable std::mutex mutex_;
    std::condition_variable ready_;
    std::deque<T> items_;
    std::uint64_t dropped_ = 0;
    bool closed_ = false;
};

} // namespace md
