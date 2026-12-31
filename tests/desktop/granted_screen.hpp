// Saída virtual já autorizada pelo portal, para os ensaios que não precisam da sessão inteira.
#pragma once

#include <atomic>
#include <mutex>
#include <optional>
#include <string>
#include <utility>

#include "md/linux/pipewire_nodes.hpp"
#include "md/linux/portal.hpp"
#include "probe.hpp"

namespace md::test {

class GrantedScreen {
  public:
    // Espera a resposta da pessoa ou do ajudante que faz o papel dela.
    explicit GrantedScreen(bool touch)
        : portal({.touch = touch, .remember = false, .token = {}},
                 {.granted =
                      [this](ScreenGrant g) {
                          const std::lock_guard lock(mutex_);
                          source = serialOf(g.node);
                          grant = std::move(g);
                      },
                  .failed = [this](Reason) { refused_ = true; },
                  .revoked = [this] { revoked = true; }}) {
        eventually(
            [this] {
                const std::lock_guard lock(mutex_);
                return grant.has_value() || refused_;
            },
            10'000);
    }

    std::optional<ScreenGrant> grant;
    std::string source; // a saída no PipeWire, pelo número de série
    std::atomic<bool> revoked{false};

  private:
    std::mutex mutex_;
    std::atomic<bool> refused_{false};

  public:
    PortalSession portal; // por último: os avisos dele chegam aos campos acima
};

} // namespace md::test
