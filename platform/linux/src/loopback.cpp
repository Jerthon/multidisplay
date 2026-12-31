// Saída V4L2, para os programas que não leem a câmera do PipeWire.
#include "loopback.hpp"

#include <fstream>
#include <string_view>
#include <utility>

#include <fcntl.h>
#include <linux/videodev2.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include "md/core/log.hpp"

namespace md {

LoopbackCamera::LoopbackCamera(UniqueFd device, Size size)
    : device_(std::move(device)), size_(size),
      yuyv_(static_cast<std::size_t>(size.width) * static_cast<std::size_t>(size.height) * 2) {}

std::string LoopbackCamera::find(const std::string& label, const std::filesystem::path& registry) {
    std::error_code error;
    for (const auto& entry : std::filesystem::directory_iterator(registry, error)) {
        std::string name;
        std::getline(std::ifstream(entry.path() / "name"), name);
        if (name == label) return "/dev/" + entry.path().filename().string();
    }
    return {};
}

std::unique_ptr<LoopbackCamera> LoopbackCamera::open(const std::string& label, Size size,
                                                     std::int32_t fps) {
    UniqueFd device(::open(find(label).c_str(), O_RDWR | O_NONBLOCK | O_CLOEXEC));
    v4l2_capability capability{};
    if (!device.valid() || ioctl(device.get(), VIDIOC_QUERYCAP, &capability) != 0) return nullptr;
    // Uma webcam comum poderia se apresentar com o mesmo nome.
    const std::string_view driver(reinterpret_cast<const char*>(capability.driver));
    if (driver != "v4l2 loopback") return nullptr;

    v4l2_format format{};
    format.type = V4L2_BUF_TYPE_VIDEO_OUTPUT;
    format.fmt.pix.width = static_cast<std::uint32_t>(size.width);
    format.fmt.pix.height = static_cast<std::uint32_t>(size.height);
    format.fmt.pix.pixelformat = V4L2_PIX_FMT_YUYV;
    format.fmt.pix.field = V4L2_FIELD_NONE;
    format.fmt.pix.bytesperline = static_cast<std::uint32_t>(size.width) * 2;
    format.fmt.pix.sizeimage = format.fmt.pix.bytesperline * format.fmt.pix.height;
    format.fmt.pix.colorspace = V4L2_COLORSPACE_REC709;
    if (ioctl(device.get(), VIDIOC_S_FMT, &format) != 0) {
        log::warn("câmera", "o dispositivo V4L2 recusou o formato");
        return nullptr;
    }
    v4l2_streamparm parameters{};
    parameters.type = V4L2_BUF_TYPE_VIDEO_OUTPUT;
    parameters.parm.output.timeperframe = {1, static_cast<std::uint32_t>(fps)};
    ioctl(device.get(), VIDIOC_S_PARM, &parameters);
    return std::unique_ptr<LoopbackCamera>(new LoopbackCamera(std::move(device), size));
}

void LoopbackCamera::write(std::span<const std::uint8_t> i420) {
    const auto width = static_cast<std::size_t>(size_.width);
    const auto height = static_cast<std::size_t>(size_.height);
    if (i420.size() < width * height * 3 / 2) return;
    const std::uint8_t* u = i420.data() + width * height;
    const std::uint8_t* v = u + width * height / 4;
    std::uint8_t* out = yuyv_.data();
    for (std::size_t row = 0; row < height; ++row) {
        const std::uint8_t* y = i420.data() + row * width;
        const std::size_t chroma = row / 2 * (width / 2);
        for (std::size_t x = 0; x < width / 2; ++x) {
            *out++ = y[x * 2];
            *out++ = u[chroma + x];
            *out++ = y[x * 2 + 1];
            *out++ = v[chroma + x];
        }
    }
    // Uma falha aqui significa apenas um quadro a menos.
    (void)!::write(device_.get(), yuyv_.data(), yuyv_.size());
}

} // namespace md
