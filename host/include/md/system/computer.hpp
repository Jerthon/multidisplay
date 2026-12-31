// O computador visto pelos aparelhos: a área de trabalho, os codecs e os dispositivos que eles dividem.
// Cada sistema operacional implementa os cabeçalhos desta pasta em platform/<sistema>.
#pragma once

#include <cstdint>
#include <memory>
#include <string_view>

#include "md/host/platform.hpp"

namespace md {

class Computer {
  public:
    Computer();
    ~Computer();
    Computer(const Computer&) = delete;
    Computer& operator=(const Computer&) = delete;

    // "linux", "windows" ou "macos". A janela explica cada função conforme o sistema.
    [[nodiscard]] static std::string_view system();
    // Falso onde a posição da tela só muda pelos ajustes do sistema.
    [[nodiscard]] static bool canArrange();
    // Falso quando parte dos programas pode não encontrar a câmera do aparelho deste número.
    [[nodiscard]] static bool cameraReachesAll(std::int32_t number);

    // A tela e os dispositivos do aparelho deste número. Só vale enquanto este objeto existir.
    [[nodiscard]] std::shared_ptr<HostPlatform> platform(std::int32_t number);

    // Se a pessoa pode mandar o sistema lembrar a autorização da tela. Desligar esquece as que já
    // foram lembradas. Sem efeito onde o sistema não pede autorização.
    void setRememberScreen(bool on);
    // O vínculo com o aparelho acabou, e o número dele pode passar a outro.
    void forget(std::int32_t number);

  private:
    struct Impl;
    const std::unique_ptr<Impl> impl_;
};

} // namespace md
