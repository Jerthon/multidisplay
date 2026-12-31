// O vídeo do aparelho simulado com os codecs do Windows.
#pragma once

#include <algorithm>
#include <chrono>
#include <functional>
#include <future>
#include <memory>
#include <optional>
#include <span>
#include <utility>

#include "h264_decoder.hpp"
#include "h264_encoder.hpp"

#undef DeviceCapabilities // o cabeçalho do Windows tem uma macro com o nome desta mensagem

namespace md::test {

using win::VideoCodec;

// Entrega cada imagem em I420, reduzida ao tamanho pedido.
class PictureDecoder {
  public:
    using Frame = std::function<void(std::span<const std::uint8_t> i420)>;

    [[nodiscard]] static std::unique_ptr<PictureDecoder>
    start(const VideoCodec& codec, Size output, Frame frame, std::function<void()> failed) {
        const auto points =
            static_cast<std::size_t>(output.width) * static_cast<std::size_t>(output.height);
        auto decoder = win::H264Decoder::open(
            codec,
            [=, nv12 = Bytes(pixels::Nv12::bytes(output)),
             i420 = Bytes(pixels::Nv12::bytes(output))](const pixels::Nv12& image) mutable {
                pixels::fit(image, Rotation::None, pixels::Nv12::over(nv12, output));
                std::copy_n(nv12.begin(), points, i420.begin());
                for (std::size_t i = 0; i < points / 4; ++i) {
                    i420[points + i] = nv12[points + 2 * i];
                    i420[points + points / 4 + i] = nv12[points + 2 * i + 1];
                }
                frame(i420);
            },
            std::move(failed));
        if (!decoder) return nullptr;
        return std::unique_ptr<PictureDecoder>(new PictureDecoder(std::move(decoder)));
    }
    bool push(BytesView annexB) { return decoder_->push(annexB); }

  private:
    explicit PictureDecoder(std::unique_ptr<win::H264Decoder> decoder)
        : decoder_(std::move(decoder)) {}
    const std::unique_ptr<win::H264Decoder> decoder_;
};

// Um quadro vermelho de 1280x720, por onde um decodificador consegue começar.
inline Bytes redFrame() {
    const std::optional<VideoCodec> codec = win::findEncoder();
    if (!codec) return {};
    std::promise<Bytes> encoded;
    const auto encoder = win::H264Encoder::open(
        *codec, {{1280, 720}, 30, 2'000'000},
        [&](Bytes&& data, Micros, bool) { encoded.set_value(std::move(data)); });
    if (!encoder) return {};
    const auto paint = [](const pixels::Nv12& image) {
        for (std::int32_t y = 0; y < image.size.height; ++y) {
            std::fill_n(image.luma + static_cast<std::size_t>(y) * image.stride, image.size.width,
                        std::uint8_t{63});
        }
        for (std::int32_t y = 0; y < image.size.height / 2; ++y) {
            std::uint8_t* const line = image.chroma + static_cast<std::size_t>(y) * image.stride;
            for (std::int32_t x = 0; x < image.size.width; x += 2) {
                line[x] = 102;
                line[x + 1] = 240;
            }
        }
    };
    if (encoder->encode(paint, Micros{0}, true) != win::H264Encoder::Result::Accepted) return {};
    auto result = encoded.get_future();
    return result.wait_for(std::chrono::seconds{3}) == std::future_status::ready ? result.get()
                                                                                 : Bytes{};
}

} // namespace md::test
