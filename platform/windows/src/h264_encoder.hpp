// Codificador H.264 do Windows, da placa de vídeo ou da própria Microsoft.
#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>

#include "md/core/bytes.hpp"
#include "md/core/clock.hpp"
#include "md/windows/media_foundation.hpp"

namespace md::win {

class H264Encoder {
  public:
    struct Settings {
        Size video;
        std::int32_t fps = 60;
        std::uint32_t bitrate = 0;
    };
    // Os da placa entregam em uma thread do sistema; o da Microsoft, dentro de encode().
    using Output = std::function<void(Bytes&& annexB, Micros captured, bool keyframe)>;

    // Nulo quando o codificador não aceita os ajustes.
    [[nodiscard]] static std::unique_ptr<H264Encoder> open(const VideoCodec& codec,
                                                           const Settings& settings, Output output);
    ~H264Encoder(); // depois disto, nada mais é entregue
    H264Encoder(const H264Encoder&) = delete;
    H264Encoder& operator=(const H264Encoder&) = delete;

    enum class Result : std::uint8_t { Accepted, Busy, Failed };
    // `draw` preenche a imagem. Busy quando os quadros anteriores ainda ocupam o codificador.
    [[nodiscard]] Result encode(const std::function<void(const pixels::Nv12& image)>& draw,
                                Micros captured, bool keyframe);
    // Falso quando a taxa só muda com um codificador novo.
    [[nodiscard]] bool setBitrate(std::uint32_t bps);

  private:
    struct Impl;
    explicit H264Encoder(std::shared_ptr<Impl> impl);
    const std::shared_ptr<Impl> impl_; // dividido com os avisos do sistema ainda a caminho
};

// O melhor que realmente produz vídeo aqui. Vazio quando não há nenhum.
[[nodiscard]] std::optional<VideoCodec> findEncoder();

} // namespace md::win
