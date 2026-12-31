// Lê a mesma imagem que o Windows entrega aos programas como webcam.
#include "../camera_feed.hpp"

#include <algorithm>
#include <utility>

#include "md/windows/camera_pipe.hpp"

namespace {

using md::win::kCameraSize;

int channel(int value) {
    return std::clamp((value + 128) / 256, 0, 255);
}

// Um ponto a cada dois, nas duas direções: é o tamanho da prévia, e cada ponto fica com as cores dele. As
// contas são as do BT.709 com níveis de 16 a 235, em 256 avos.
QImage preview(const md::Bytes& frame) {
    const int width = kCameraSize.width / 2;
    const int height = kCameraSize.height / 2;
    const std::uint8_t* const colors =
        frame.data() + std::ptrdiff_t{kCameraSize.width} * kCameraSize.height;
    QImage image(width, height, QImage::Format_RGB32);
    for (int y = 0; y < height; ++y) {
        const std::uint8_t* const luma = frame.data() + std::ptrdiff_t{kCameraSize.width} * y * 2;
        const std::uint8_t* const chroma = colors + std::ptrdiff_t{kCameraSize.width} * y;
        auto* const line = reinterpret_cast<QRgb*>(image.scanLine(y));
        for (int x = 0; x < width; ++x) {
            const int light = 298 * (luma[2 * x] - 16);
            const int blue = chroma[2 * x] - 128;
            const int red = chroma[2 * x + 1] - 128;
            line[x] = qRgb(channel(light + 459 * red), channel(light - 55 * blue - 136 * red),
                           channel(light + 541 * blue));
        }
    }
    return image;
}

} // namespace

struct CameraFeed::Impl {
    Impl(const QString& node, Show show)
        : reader(node.toStdWString(),
                 [show = std::move(show)](md::Bytes& frame) { show(preview(frame)); }) {}
    md::win::CameraReader reader;
};

std::unique_ptr<CameraFeed> CameraFeed::open(const QString& node, Show show) {
    return std::unique_ptr<CameraFeed>(
        new CameraFeed(std::make_unique<Impl>(node, std::move(show))));
}

CameraFeed::CameraFeed(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
CameraFeed::~CameraFeed() = default;
