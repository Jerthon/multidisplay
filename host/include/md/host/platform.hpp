// O que o Host precisa do sistema operacional. Cada objeto devolvido mantém um recurso vivo, e
// destruí-lo desfaz somente o que ele criou.
#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>

#include "md/core/arrangement.hpp"
#include "md/core/bytes.hpp"
#include "md/core/clock.hpp"
#include "md/core/touch.hpp"
#include "md/core/types.hpp"
#include "md/core/viewport.hpp"

namespace md {

// Quem está diante do computador, segundo o sistema.
enum class Presence : std::uint8_t {
    Here,
    Locked, // a tela de bloqueio está na frente
    Away,   // outra pessoa assumiu o computador, ou ele vai dormir
};

// Lugar e escala da tela do aparelho na área de trabalho.
struct Placement {
    double scale = 1.0;
    std::optional<Spot> spot; // vazio: onde o ambiente a pôs
    friend bool operator==(const Placement&, const Placement&) = default;
};

// Como a imagem deve ser produzida.
struct ScreenStream {
    Size display; // área lógica da saída virtual
    Size video;   // pixels codificados
    std::int32_t fps = 60;
    std::uint32_t bitrate = 0;
    bool mirrored = false; // a pessoa aceita que a saída repita outra tela
};

// Saída virtual da área de trabalho. Os métodos rodam em uma única thread.
class VirtualScreen {
  public:
    // Como um arrange() terminou.
    struct Arrangement {
        std::string output; // nome da saída na área de trabalho
        Placement requested;
        std::optional<Placement> settled; // vazio: o ambiente não a deixou onde foi pedido
        // O lugar mudou por outro motivo: a pessoa mexeu nas telas pelos ajustes do sistema, ou a de
        // outro aparelho, em que esta se apoiava, saiu dali. Vale para as próximas conexões.
        bool adjusted = false;
    };

    // Chamados em threads do sistema.
    struct Events {
        std::function<void()> opened; // a pessoa autorizou
        // Recusada, sem suporte ou encerrada pelo ambiente. O objeto não serve mais.
        std::function<void(Reason)> closed;
        std::function<void(Bytes&& annexB, Micros captured, bool keyframe)> frame;
        // Consultado antes de codificar. Verdadeiro descarta a imagem que acabou de chegar.
        std::function<bool()> congested;
        std::function<void(const Arrangement&)> arranged;
        // Se a saída repete outra tela em vez de estender a área de trabalho. Só no Windows, onde a
        // pessoa escolhe isso com Windows + P.
        std::function<void(bool on)> mirrored;
    };

    VirtualScreen() = default;
    VirtualScreen(const VirtualScreen&) = delete;
    VirtualScreen& operator=(const VirtualScreen&) = delete;
    virtual ~VirtualScreen() = default;

    // Começa ou recomeça a captura, ajustando a saída ao tamanho pedido. Não bloqueia: uma falha
    // chega por `closed`.
    virtual void start(const ScreenStream& stream) = 0;
    // Para a captura e mantém a saída com suas janelas. Nenhum quadro é entregue depois.
    virtual void stop() = 0;
    virtual void setVideo(Size video, std::int32_t fps) = 0;
    virtual void setBitrate(std::uint32_t bps) = 0;
    virtual void requestKeyframe() = 0;
    // Tempo de codificação dividido pelo intervalo entre quadros.
    [[nodiscard]] virtual double encodeLoad() const = 0;

    // Nulo quando o toque não foi concedido junto com a tela.
    [[nodiscard]] virtual TouchInjector* touch() = 0;

    // Diz onde a saída fica, inclusive quando ela mudar de tamanho. Antes de start(), é onde ela vai
    // nascer. Não bloqueia: o resultado chega por `arranged`. Sem efeito onde o ambiente não permite.
    virtual void arrange(const Placement& placement) = 0;
    // Posição em vigor, inclusive a que a pessoa ajustou pelo sistema. Vazia antes de a saída ser
    // posicionada. Pode levar até um segundo.
    [[nodiscard]] virtual std::optional<Placement> placement() = 0;
};

// Webcam que os programas do computador enxergam.
class CameraOutput {
  public:
    // Chamados em threads do sistema.
    struct Events {
        std::function<void()> keyframeNeeded; // falta um quadro inteiro para a imagem voltar
        // O vídeo não pode mais ser aberto. Uma vez por setOpen(true), que é também o que refaz tudo.
        std::function<void()> failed;
    };

    CameraOutput() = default;
    CameraOutput(const CameraOutput&) = delete;
    CameraOutput& operator=(const CameraOutput&) = delete;
    virtual ~CameraOutput() = default;

    // Fechada, mostra um quadro neutro e ignora o que ainda estiver sendo decodificado.
    virtual void setOpen(bool open) = 0;
    virtual void setRotation(Rotation rotation) = 0;
    // Thread de rede.
    virtual void push(BytesView annexB) = 0;
    [[nodiscard]] virtual bool inUse() const = 0;
};

// Dispositivo de som que existe enquanto o objeto viver.
class AudioDevice {
  public:
    AudioDevice() = default;
    AudioDevice(const AudioDevice&) = delete;
    AudioDevice& operator=(const AudioDevice&) = delete;
    virtual ~AudioDevice() = default;

    // Se o aparelho está usando este som agora. Começa sem usar. Só interessa onde manter o som aberto
    // custa algo, como no Windows e no macOS, que deixariam de adormecer sozinhos.
    virtual void setActive(bool /*active*/) {}
};

// Como um dispositivo do aparelho aparece neste computador.
struct DeviceName {
    std::string label; // o que a pessoa lê na lista dos programas
    std::string node;  // o que o identifica para o sistema
};

// O que esta máquina oferece e com que nomes tudo aparece nela.
struct HostAbilities {
    std::array<bool, kFeatureCount> available{};
    // Os que o sistema não tem como oferecer ficam sem nome. Alto-falantes sem nome, mas disponíveis,
    // repetem o som que já toca neste computador, em vez de serem uma saída a escolher.
    DeviceName speakers;
    DeviceName microphone;
    DeviceName camera;
    std::string screen; // como o lugar das outras telas se refere à deste aparelho
    std::string encoder;
    bool placement = false; // a posição pode ser ajustada por aqui
};

// Tudo o que o motor precisa do sistema operacional do computador.
class HostPlatform {
  public:
    HostPlatform() = default;
    HostPlatform(const HostPlatform&) = delete;
    HostPlatform& operator=(const HostPlatform&) = delete;
    virtual ~HostPlatform() = default;

    [[nodiscard]] virtual HostAbilities abilities() = 0;
    // Falso quando a última resposta de abilities() deixou de valer: o serviço de mídia do sistema
    // reiniciou e levou a tela e os dispositivos, ou só agora ficou disponível.
    [[nodiscard]] virtual bool intact() = 0;
    // O resultado chega por `opened` ou `closed`, depois da resposta da pessoa.
    [[nodiscard]] virtual std::unique_ptr<VirtualScreen>
    openScreen(bool withTouch, VirtualScreen::Events events) = 0;
    // Retornos em tempo real: estéreo intercalado na saída, mono na entrada, sempre a 48 kHz.
    [[nodiscard]] virtual std::unique_ptr<AudioDevice>
    openSpeakers(std::function<void(std::span<const float>)> sink) = 0;
    [[nodiscard]] virtual std::unique_ptr<AudioDevice>
    openMicrophone(std::function<void(std::span<float>)> source) = 0;
    [[nodiscard]] virtual std::unique_ptr<CameraOutput> openCamera(CameraOutput::Events events) = 0;
};

} // namespace md
