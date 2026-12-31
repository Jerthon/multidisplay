// Quadro H.264 como sai do codificador da Apple, entregue no formato do motor.
#pragma once

#include <CoreMedia/CoreMedia.h>

#include "md/core/bytes.hpp"

namespace md::ios {

struct EncodedFrame {
    Bytes annexB; // vazio quando não há imagem
    bool keyframe = false;
};

[[nodiscard]] EncodedFrame readFrame(CMSampleBufferRef sample);

} // namespace md::ios
