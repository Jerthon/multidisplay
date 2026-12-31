// Lugar da sessão atual. O executor a cria e destrói; as threads de mídia só a usam por empréstimo.
#pragma once

#include <memory>
#include <mutex>
#include <shared_mutex>
#include <utility>

#include "md/core/session.hpp"

namespace md {

class SessionSlot {
  public:
    // Somente no executor.
    void set(std::unique_ptr<Session> session) {
        reset();
        const std::unique_lock lock(mutex_);
        session_ = std::move(session);
    }
    void reset() {
        std::unique_ptr<Session> old;
        {
            const std::unique_lock lock(mutex_);
            old = std::move(session_);
        }
        // Destruída fora da trava: o fim da sessão espera eventos que também podem pedi-la.
    }
    [[nodiscard]] Session* get() const { return session_.get(); }

    // Qualquer thread. Falso quando não há sessão ou `action` devolve falso.
    template <class F>
    bool use(F&& action) const {
        const std::shared_lock lock(mutex_);
        return session_ && std::forward<F>(action)(*session_);
    }

  private:
    mutable std::shared_mutex mutex_;
    std::unique_ptr<Session> session_;
};

} // namespace md
