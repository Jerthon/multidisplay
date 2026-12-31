// Dispositivos que os outros programas enxergam: alto-falantes, microfone e câmera do aparelho.
#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <string>

#include "md/core/types.hpp"
#include "md/host/platform.hpp"
#include "md/linux/portal.hpp"

namespace md {

// Conexão com o PipeWire e sua thread de controle. Os dispositivos precisam terminar antes dela.
class PipeWireHost {
  public:
    // Nulo quando o servidor de mídia da sessão não está disponível.
    [[nodiscard]] static std::shared_ptr<PipeWireHost> connect();
    ~PipeWireHost();
    PipeWireHost(const PipeWireHost&) = delete;
    PipeWireHost& operator=(const PipeWireHost&) = delete;

    // Falso depois que o servidor de mídia reinicia; é preciso conectar de novo.
    [[nodiscard]] bool alive() const;

    struct Impl;
    [[nodiscard]] Impl& impl() { return *impl_; }

  private:
    PipeWireHost();
    std::unique_ptr<Impl> impl_;
};

// Uma conexão nova, para quem só precisa do descritor. O portal também entregaria uma, mas no Ubuntu
// 26.04 esse pedido às vezes o trava por mais de um minuto. Inválido sem o servidor de mídia.
[[nodiscard]] UniqueFd openPipeWire();

// O número de série de um nó. Ao contrário do id, ele nunca passa a ser de outro. Vazio quando o nó
// não existe ou o servidor de mídia não respondeu.
[[nodiscard]] std::string serialOf(std::uint32_t node);

// O som que os programas mandam para cá vai para o aparelho.
class VirtualSpeakers {
  public:
    // Thread de tempo real: amostras estéreo intercaladas a 48 kHz.
    using Sink = std::function<void(std::span<const float>)>;
    [[nodiscard]] static std::unique_ptr<VirtualSpeakers> create(std::shared_ptr<PipeWireHost> host,
                                                                 const DeviceName& name, Sink sink);
    ~VirtualSpeakers();

  private:
    struct Impl;
    explicit VirtualSpeakers(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};

// Entrega a voz do aparelho, ou silêncio.
class VirtualMicrophone {
  public:
    // Thread de tempo real: precisa preencher tudo, em mono a 48 kHz.
    using Source = std::function<void(std::span<float>)>;
    [[nodiscard]] static std::unique_ptr<VirtualMicrophone>
    create(std::shared_ptr<PipeWireHost> host, const DeviceName& name, Source source);
    ~VirtualMicrophone();

  private:
    struct Impl;
    explicit VirtualMicrophone(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};

// Mostra a imagem da câmera do aparelho, ou um quadro neutro.
class VirtualCamera {
  public:
    static constexpr Size kSize{1280, 720};
    static constexpr std::int32_t kFps = 30;
    // Imagem mostrada enquanto a câmera do aparelho está desligada.
    [[nodiscard]] static std::span<const std::uint8_t> neutralFrame();

    [[nodiscard]] static std::unique_ptr<VirtualCamera> create(std::shared_ptr<PipeWireHost> host,
                                                               const DeviceName& name);
    ~VirtualCamera();

    // Qualquer thread. Quadro I420 em kSize.
    void show(std::span<const std::uint8_t> i420);
    // Volta ao quadro neutro. A última imagem nunca fica congelada.
    void clear();
    // Algum programa está usando a câmera agora.
    [[nodiscard]] bool inUse() const;

  private:
    struct Impl;
    explicit VirtualCamera(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};

} // namespace md
