// Porta entre duas partes com threads próprias: depois de close(), nada mais passa.
#pragma once

#include <mutex>
#include <shared_mutex>
#include <utility>

#include "md/core/transport.hpp"

namespace md {

template <class T>
class Gate {
  public:
    void open(T& target) {
        const std::unique_lock lock(mutex_);
        target_ = &target;
    }
    // Espera os eventos em andamento terminarem.
    void close() {
        const std::unique_lock lock(mutex_);
        target_ = nullptr;
    }
    // Entrega um evento, ou nada se a porta já fechou.
    template <class F>
    void deliver(F&& event) {
        const std::shared_lock lock(mutex_);
        if (target_ != nullptr) std::forward<F>(event)(*target_);
    }

  private:
    std::shared_mutex mutex_;
    T* target_ = nullptr;
};

// Garante a promessa do Transport: depois do fim, nenhum evento chega ao ouvinte.
using EventGate = Gate<TransportListener>;

} // namespace md
