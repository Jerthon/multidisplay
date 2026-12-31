// Acompanha bloqueio de tela, troca de usuário e suspensão.
#pragma once

#include <functional>
#include <memory>

#include "md/host/platform.hpp"

namespace md {

class SessionWatch {
  public:
    // `changed` roda na thread de observação, uma vez a cada mudança a partir de Here. A suspensão
    // só prossegue depois que ele retorna.
    explicit SessionWatch(std::function<void(Presence)> changed);
    ~SessionWatch();
    SessionWatch(const SessionWatch&) = delete;
    SessionWatch& operator=(const SessionWatch&) = delete;

  private:
    struct Impl;
    const std::unique_ptr<Impl> impl_;
};

} // namespace md
