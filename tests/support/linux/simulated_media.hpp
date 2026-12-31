// O vídeo do aparelho simulado com os codecs do Linux.
#pragma once

#include <cstdlib>
#include <fstream>
#include <iterator>
#include <string>

#include "md/linux/video.hpp"

namespace md::test {

// Entrega cada imagem em I420, reduzida ao tamanho pedido.
using PictureDecoder = CameraDecoder;

// Um quadro vermelho de 1280x720, por onde um decodificador consegue começar.
inline Bytes redFrame() {
    const char* path = "/tmp/md-red.h264";
    const std::string command =
        std::string("gst-launch-1.0 -q videotestsrc num-buffers=1 pattern=red "
                    "! video/x-raw,format=I420,width=1280,height=720 "
                    "! openh264enc ! h264parse "
                    "! video/x-h264,stream-format=byte-stream,alignment=au "
                    "! filesink location=") +
        path;
    if (std::system(command.c_str()) != 0) return {};
    std::ifstream file(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(file), {}};
}

} // namespace md::test
