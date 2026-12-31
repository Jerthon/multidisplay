// Espera por condição usada nos testes que cruzam threads.
#pragma once

#include <condition_variable>
#include <mutex>
#include <utility>

#include "md/core/clock.hpp"

namespace md::test {

// Estado observado, com espera por condição.
class Observed {
  public:
    template <class F>
    void change(F&& action) {
        const std::lock_guard lock(mutex_);
        action();
        wake_.notify_all();
    }
    // O limite só pesa quando algo falha: com folga, um computador ocupado não vira falha.
    template <class F>
    bool wait(F&& ready, Millis limit = Millis{30'000}) {
        std::unique_lock lock(mutex_);
        return wake_.wait_for(lock, limit, std::forward<F>(ready));
    }
    // Fora de wait(), o estado só pode ser lido sob a trava: o motor continua publicando.
    template <class F>
    auto read(F&& value) {
        const std::lock_guard lock(mutex_);
        return value();
    }

  private:
    std::mutex mutex_;
    std::condition_variable wake_;
};

} // namespace md::test
