// Codecs do Windows (Media Foundation): a entrada na biblioteca e o que o codificador e o decodificador
// têm em comum.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include <mfapi.h>
#include <mfidl.h>
#include <mftransform.h>

#include "md/core/bytes.hpp"
#include "md/core/clock.hpp"
#include "md/core/types.hpp"
#include "md/media/pixels.hpp"
#include "md/windows/com.hpp"

namespace md::win {

// As edições N do Windows vêm sem o Media Foundation, e o programa precisa abrir também nelas. Por isso
// as funções são procuradas durante a execução, e não ligadas ao programa.
struct MediaFoundation {
    decltype(&::MFStartup) startup = nullptr;
    decltype(&::MFCreateMediaType) createType = nullptr;
    decltype(&::MFCreateSample) createSample = nullptr;
    decltype(&::MFCreateMemoryBuffer) createBuffer = nullptr;
    decltype(&::MFCreateVideoSampleAllocatorEx) createAllocator = nullptr;
    decltype(&::MFTEnumEx) findTransforms = nullptr;

    // Nulo quando este Windows não o tem.
    [[nodiscard]] static const MediaFoundation* get();
};

// Um codec disponível nesta máquina.
struct VideoCodec {
    GUID id{};
    std::string label; // para a tela de diagnóstico
    bool hardware = false;
};

[[nodiscard]] std::vector<VideoCodec> encoders();
// Vazio quando o Windows não tem nenhum.
[[nodiscard]] std::optional<VideoCodec> decoder();
[[nodiscard]] Com<IMFTransform> create(const VideoCodec& codec, bool encoder);

// O formato da imagem sem compressão: NV12 com as cores do protocolo.
[[nodiscard]] Com<IMFMediaType> imageType(Size size, std::int32_t fps);
void describeColors(IMFMediaType* type);

// Dá acesso à imagem guardada em uma amostra, esteja ela em que memória estiver.
class MappedImage {
  public:
    // `height` é o de cada coluna guardada, que pode passar do da imagem.
    MappedImage(IMFSample* sample, Size size, std::int32_t height);
    ~MappedImage();
    MappedImage(const MappedImage&) = delete;
    MappedImage& operator=(const MappedImage&) = delete;

    [[nodiscard]] bool valid() const { return image_.luma != nullptr; }
    [[nodiscard]] const pixels::Nv12& image() const { return image_; }

  private:
    Com<IMFMediaBuffer> buffer_;
    Com<IMF2DBuffer> planar_;
    pixels::Nv12 image_;
};

// Copia o conteúdo de uma amostra que não é imagem.
[[nodiscard]] Bytes contentOf(IMFSample* sample);

// O Media Foundation conta o tempo em décimos de microssegundo.
[[nodiscard]] constexpr LONGLONG toSampleTime(Micros time) {
    return time.count() * 10;
}
[[nodiscard]] constexpr Micros fromSampleTime(LONGLONG time) {
    return Micros{time / 10};
}

} // namespace md::win
