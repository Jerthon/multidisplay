// A câmera do aparelho na lista de câmeras do computador. Só do Windows 11 em diante um programa pode
// acrescentar uma sem driver.
#pragma once

#include <memory>
#include <string>

#include "md/windows/com.hpp"

namespace md::win {

struct IMFVirtualCamera;

class VirtualCamera {
  public:
    // Se este Windows aceita câmeras assim e se o instalador registrou a nossa.
    [[nodiscard]] static bool supported();
    // Sai da lista quando o objeto termina. `pipe` é de onde vem a imagem. Pode levar alguns segundos;
    // nulo quando o Windows recusa.
    [[nodiscard]] static std::unique_ptr<VirtualCamera> open(const std::string& label,
                                                             const std::wstring& pipe);
    ~VirtualCamera();
    VirtualCamera(const VirtualCamera&) = delete;
    VirtualCamera& operator=(const VirtualCamera&) = delete;

  private:
    explicit VirtualCamera(Com<IMFVirtualCamera> camera);
    const Com<IMFVirtualCamera> camera_;
};

} // namespace md::win
