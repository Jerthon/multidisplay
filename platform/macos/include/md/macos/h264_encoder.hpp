// Codificador H.264 do macOS (VideoToolbox).
#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include <CoreVideo/CoreVideo.h>
#include <VideoToolbox/VideoToolbox.h>

#include "md/core/bytes.hpp"
#include "md/core/clock.hpp"
#include "md/core/types.hpp"
#include "md/macos/cf.hpp"

namespace md {

// Um modo de codificar que funciona neste computador.
struct VideoCodec {
    std::string label; // para a tela de diagnóstico
    bool hardware = false;
    // O modo feito para conversas e jogos, que só existe na placa de vídeo. Cada quadro sai logo depois
    // de entrar e quase nunca passa da taxa.
    bool lowLatency = false;
};

// O melhor que realmente produz vídeo aqui. Vazio quando nenhum produz.
[[nodiscard]] std::optional<VideoCodec> findEncoder();

// Tudo, menos a entrega, em uma única fila.
class H264Encoder {
  public:
    struct Settings {
        Size video;
        std::int32_t fps = 60;
        std::uint32_t bitrate = 0;
    };
    struct Frame {
        Bytes annexB; // vazio quando o codificador deixou a imagem de lado
        Micros captured{0};
        // Dispensa os quadros anteriores ou, se a imagem ficou de lado, deveria dispensar.
        bool keyframe = false;
    };
    // Chamado em uma thread do sistema, uma vez para cada imagem aceita e na mesma ordem.
    using Output = std::function<void(Frame&&)>;

    // Nulo quando o codificador não aceita os ajustes.
    [[nodiscard]] static std::unique_ptr<H264Encoder> open(const VideoCodec& codec,
                                                           const Settings& settings, Output output);
    ~H264Encoder(); // depois disto, nada mais é entregue
    H264Encoder(const H264Encoder&) = delete;
    H264Encoder& operator=(const H264Encoder&) = delete;

    // Uma imagem de outro tamanho é esticada. Cada `captured` precisa ser maior que o anterior. Falso
    // quando o codificador parou de funcionar e só outro resolve.
    [[nodiscard]] bool encode(CVPixelBufferRef image, Micros captured, bool keyframe);
    void setRate(std::uint32_t bitrate, std::int32_t fps);

    [[nodiscard]] const Settings& settings() const { return settings_; }
    // Verdadeiro quando é a placa de vídeo que codifica.
    [[nodiscard]] bool hardware() const;

  private:
    H264Encoder(bool lowLatency, Output output)
        : lowLatency_(lowLatency), output_(std::move(output)) {}
    [[nodiscard]] bool create(const Settings& settings);
    bool set(CFStringRef property, CFTypeRef value) const;
    static void finished(void* self, void* mark, OSStatus status, VTEncodeInfoFlags flags,
                         CMSampleBufferRef sample);

    const bool lowLatency_;
    const Output output_;
    cf::Owned<VTCompressionSessionRef> session_;
    Settings settings_;
};

} // namespace md
