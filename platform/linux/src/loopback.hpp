// Webcam V4L2 pelo módulo v4l2loopback, para programas que não usam a câmera do PipeWire.
#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <span>
#include <string>
#include <vector>

#include "md/core/types.hpp"
#include "md/linux/portal.hpp"

namespace md {

class LoopbackCamera {
  public:
    static constexpr const char* kLabel = "MultiDisplay Camera"; // a do primeiro aparelho

    // Caminho do dispositivo criado com este nome: outros programas, como o OBS, têm os seus. O nome
    // vem do registro do sistema, sem abrir nenhuma webcam. Vazio quando não há.
    [[nodiscard]] static std::string
    find(const std::string& label,
         const std::filesystem::path& registry = "/sys/class/video4linux");
    // Nulo quando ele não existe ou o acesso é negado.
    [[nodiscard]] static std::unique_ptr<LoopbackCamera> open(const std::string& label, Size size,
                                                              std::int32_t fps);

    void write(std::span<const std::uint8_t> i420);

  private:
    LoopbackCamera(UniqueFd device, Size size);

    UniqueFd device_;
    Size size_;
    std::vector<std::uint8_t> yuyv_;
};

} // namespace md
