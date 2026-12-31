// Cópia da imagem de um monitor, entregue pela placa de vídeo (Desktop Duplication).
#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>

#include <d3d11.h>
#include <dxgi1_2.h>

#include "md/core/clock.hpp"
#include "md/media/pixels.hpp"
#include "md/windows/com.hpp"

namespace md::win {

class Duplication {
  public:
    enum class Failure : std::uint8_t {
        Gone,      // o monitor não existe mais
        Protected, // uma tela de senha do Windows está na frente, e ninguém pode vê-la
        Refused,   // a placa de vídeo não oferece a cópia
    };
    enum class Update : std::uint8_t { Image, Nothing, Lost };

    // `device` é o nome que o Windows dá ao monitor. Nulo com o motivo em `failure`.
    [[nodiscard]] static std::unique_ptr<Duplication> open(const std::wstring& device,
                                                           Failure& failure);
    ~Duplication();
    Duplication(const Duplication&) = delete;
    Duplication& operator=(const Duplication&) = delete;

    [[nodiscard]] Size size() const { return size_; }
    // Espera a tela ou o ponteiro mudarem. Lost pede para abrir de novo: o monitor mudou de tamanho, ou
    // o Windows trocou de área de trabalho.
    [[nodiscard]] Update wait(Millis limit);
    // Entrega a última imagem, já com o ponteiro. Falso quando a placa de vídeo não responde.
    bool read(const std::function<void(const pixels::Bgra& image)>& use);

  private:
    Duplication() = default;
    [[nodiscard]] bool connect(const std::wstring& device, Failure& failure);
    void updatePointer(const DXGI_OUTDUPL_FRAME_INFO& frame);

    Com<ID3D11Device> device_;
    Com<ID3D11DeviceContext> context_;
    Com<IDXGIOutputDuplication> duplication_;
    Com<ID3D11Texture2D> last_;    // só a placa lê
    Com<ID3D11Texture2D> staging_; // de onde o processador lê
    Size size_;
    bool started_ = false; // já veio a primeira imagem
    bool holding_ = false; // um quadro do sistema ainda não devolvido
    pixels::Pointer pointer_;
    POINT corner_{};
    bool visible_ = false;
};

} // namespace md::win
