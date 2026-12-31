// Captura a tela de um aparelho (ScreenCaptureKit) e entrega H.264 pronto para envio, sem guardar imagens
// antigas.
#pragma once

#include <cstdint>
#include <functional>
#include <memory>

#include <CoreGraphics/CoreGraphics.h>

#include "md/core/bytes.hpp"
#include "md/core/clock.hpp"
#include "md/core/types.hpp"
#include "md/macos/h264_encoder.hpp"

namespace md {

class ScreenEncoder {
  public:
    // Chamados em threads do sistema.
    struct Events {
        std::function<void(Bytes&& annexB, Micros captured, bool keyframe)> frame;
        // Consultado antes de cada quadro. Verdadeiro descarta a imagem ainda não codificada.
        std::function<bool()> congested;
        std::function<void(Reason)> failed; // uma vez; o objeto não serve mais
        // Consultado enquanto a captura abre. Verdadeiro diz que a tela não tem mais uso.
        std::function<bool()> dismissed = {};
    };

    // Espera a captura começar. Nulo quando ela não começou, com o motivo em `failed`.
    [[nodiscard]] static std::unique_ptr<ScreenEncoder> start(CGDirectDisplayID display,
                                                              const VideoCodec& codec,
                                                              const H264Encoder::Settings& settings,
                                                              Events events);
    ~ScreenEncoder(); // depois disto, nada mais é chamado
    ScreenEncoder(const ScreenEncoder&) = delete;
    ScreenEncoder& operator=(const ScreenEncoder&) = delete;

    void setBitrate(std::uint32_t bps);
    void setVideo(Size video, std::int32_t fps);
    void forceKeyframe();
    // A tela mudou de escala, e a captura precisa saber. Não espera.
    void refresh();
    // Tempo de codificação dividido pelo intervalo entre quadros.
    [[nodiscard]] double load() const;

  private:
    struct Impl;
    explicit ScreenEncoder(std::shared_ptr<Impl> impl);
    const std::shared_ptr<Impl> impl_; // dividido com as respostas do sistema ainda a caminho
};

} // namespace md
