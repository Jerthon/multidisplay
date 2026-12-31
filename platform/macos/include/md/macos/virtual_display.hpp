// A tela virtual de um aparelho, vista pelo agente. Quem a segura é outro processo, o
// multidisplay-display, que só existe para isso.
#pragma once

#include <cstdint>
#include <memory>
#include <mutex>
#include <vector>

#include <CoreGraphics/CoreGraphics.h>
#include <sys/types.h>

#include "md/core/types.hpp"

namespace md {

// Some da área de trabalho quando o objeto termina.
class VirtualDisplay {
  public:
    struct Shape {
        Size pixels;
        double scale = 1.0;
        std::vector<double> scales; // as que o macOS aceita neste tamanho
    };

    // Falso quando esta versão do macOS não cria telas do jeito que o MultiDisplay conhece.
    [[nodiscard]] static bool supported();
    // `number` é o do aparelho. Nulo quando a tela não apareceu.
    [[nodiscard]] static std::unique_ptr<VirtualDisplay> create(std::int32_t number, Size pixels,
                                                                double scale);
    ~VirtualDisplay();
    VirtualDisplay(const VirtualDisplay&) = delete;
    VirtualDisplay& operator=(const VirtualDisplay&) = delete;

    // Muda o tamanho, o sentido ou a escala com as janelas no lugar. Falso quando ela não comporta.
    [[nodiscard]] bool reshape(Size pixels, double scale);
    // Falso quando o processo que a segura terminou, e ela com ele.
    [[nodiscard]] bool alive() const;

    [[nodiscard]] CGDirectDisplayID id() const { return id_; }
    // Qualquer thread.
    [[nodiscard]] Shape shape() const;

  private:
    VirtualDisplay(pid_t holder, int channel) : holder_(holder), channel_(channel) {}

    const pid_t holder_;
    const int channel_;
    CGDirectDisplayID id_ = kCGNullDirectDisplay;
    mutable std::mutex mutex_;
    Shape shape_;
};

} // namespace md
