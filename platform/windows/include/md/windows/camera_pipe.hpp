// A imagem da câmera de um aparelho, do agente para quem a mostra: a webcam que o Windows oferece aos
// programas e a prévia da janela. O pipe leva só quadros inteiros, um atrás do outro, em NV12.
#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <thread>

#include "md/core/bytes.hpp"
#include "md/core/types.hpp"
#include "md/media/pixels.hpp"
#include "md/windows/win32.hpp"

namespace md::win {

inline constexpr Size kCameraSize{1280, 720};
inline constexpr std::int32_t kCameraFps = 30;
inline constexpr std::size_t kCameraFrame = pixels::Nv12::bytes(kCameraSize);

// `account` é a conta do agente, e `number`, o aparelho.
[[nodiscard]] std::wstring cameraPipe(const std::wstring& account, std::int32_t number);
// Se o nome é de um pipe destes. A biblioteca da câmera roda dentro de um serviço do Windows e recebe o
// nome de qualquer programa: outro caminho a faria abrir um arquivo ou um computador da rede.
[[nodiscard]] bool isCameraPipe(std::wstring_view name);

// Recebe a imagem, voltando a procurar por ela sempre que o agente sumir.
class CameraReader {
  public:
    // Thread própria. Quem recebe pode ficar com o bloco, deixando outro do mesmo tamanho no lugar.
    using Frame = std::function<void(Bytes& frame)>;
    CameraReader(std::wstring pipe, Frame frame);
    ~CameraReader(); // depois disto, nada mais é chamado
    CameraReader(const CameraReader&) = delete;
    CameraReader& operator=(const CameraReader&) = delete;

  private:
    void run();
    [[nodiscard]] bool read(HANDLE pipe, Bytes& frame) const;

    const std::wstring name_;
    const Frame frame_;
    const Handle stop_ = newEvent();
    std::thread thread_; // por último: usa os anteriores
};

} // namespace md::win
