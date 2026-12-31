// As telas deste Mac, para a mesa arrumá-las. As dos aparelhos mudam pelo processo que segura cada uma.
#pragma once

#include <functional>
#include <map>
#include <mutex>

#include <CoreGraphics/CoreGraphics.h>

#include "md/host/layout.hpp"
#include "md/macos/virtual_display.hpp"

namespace md {

// Salvo a leitura, que serve a qualquer thread, tudo roda na fila da área de trabalho.
class DisplayBoard {
  public:
    DisplayBoard() = default;
    DisplayBoard(const DisplayBoard&) = delete;
    DisplayBoard& operator=(const DisplayBoard&) = delete;

    // `reshaped` avisa que a mesa trocou a escala da tela.
    void add(VirtualDisplay& display, std::function<void()> reshaped);
    void remove(const VirtualDisplay& display);
    // Só vale enquanto este objeto existir.
    [[nodiscard]] layout::Environment environment();

  private:
    struct Own {
        VirtualDisplay* display = nullptr;
        std::function<void()> reshaped;
    };

    [[nodiscard]] layout::Desktop read() const;
    [[nodiscard]] bool apply(const layout::Desktop& wanted) const;
    [[nodiscard]] Own own(CGDirectDisplayID id) const;

    mutable std::mutex mutex_;
    std::map<CGDirectDisplayID, Own> own_;
};

} // namespace md
