// Captura a tela de um aparelho e entrega H.264 pronto para envio, sem guardar quadros antigos.
#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>

#include "displays.hpp"
#include "duplication.hpp"
#include "h264_encoder.hpp"
#include "md/core/quality.hpp"
#include "md/media/pixels.hpp"
#include "md/windows/win32.hpp"

namespace md::win {

class ScreenEncoder {
  public:
    // Chamados em threads próprias ou do sistema.
    struct Events {
        std::function<void(Bytes&& annexB, Micros captured, bool keyframe)> frame;
        // Consultado antes de cada quadro. Verdadeiro descarta a imagem ainda não codificada.
        std::function<bool()> congested;
        // Uma vez; o objeto não serve mais. Replaced quando a tela passou a repetir outra ou deixou de
        // repetir, e a captura precisa recomeçar onde ela estiver.
        std::function<void(Reason)> failed;
        // Como a tela está agora. Vazio quando ela não está na área de trabalho.
        std::function<std::optional<Display>()> locate;
    };

    ScreenEncoder(Display display, VideoCodec codec, const H264Encoder::Settings& settings,
                  Events events);
    ~ScreenEncoder(); // depois disto, nada mais é chamado
    ScreenEncoder(const ScreenEncoder&) = delete;
    ScreenEncoder& operator=(const ScreenEncoder&) = delete;

    void setBitrate(std::uint32_t bps);
    void setVideo(Size video, std::int32_t fps);
    void forceKeyframe();
    // Tempo de codificação dividido pelo intervalo entre quadros.
    [[nodiscard]] double load() const { return load_; }

  private:
    // De onde vem a imagem a codificar.
    enum class Picture : std::uint8_t {
        None,
        Screen,
        Black, // o Windows esconde a tela atrás de uma de senha
    };

    void run();
    void watch(Micros now);
    [[nodiscard]] bool mirrored() const { return !display_.twin.empty(); }
    // Abre a cópia da tela ou da que ela repete, que mostra o mesmo.
    [[nodiscard]] std::unique_ptr<Duplication> duplicate(Duplication::Failure& failure) const;
    // Abre a captura. Quando já não adianta insistir, diz por quê.
    [[nodiscard]] Reason open(Micros now);
    [[nodiscard]] bool admit(Micros now);
    [[nodiscard]] bool encode(Micros now);
    // Deixa o codificador com os ajustes pedidos. Falso quando ele não os aceita.
    [[nodiscard]] bool prepare(const H264Encoder::Settings& wanted);
    void encoded(Bytes&& data, Micros captured, bool keyframe);
    [[nodiscard]] Micros interval() const { return Micros{interval_}; }

    const Display display_;
    const VideoCodec codec_;
    const Events events_;
    const Handle stop_ = newEvent();
    std::atomic<double> load_{0.0};
    std::atomic<Micros::rep> interval_;
    std::atomic<std::uint32_t> bitrate_;

    std::mutex mutex_;
    H264Encoder::Settings wanted_;
    bool keyframe_ = true;
    StillImage still_;

    // Só na thread da captura.
    std::unique_ptr<Duplication> duplication_;
    std::unique_ptr<H264Encoder> encoder_;
    H264Encoder::Settings current_; // os do codificador em uso
    pixels::ScreenConverter converter_;
    FrameLimiter limiter_;
    Picture picture_ = Picture::None;
    bool fresh_ = false; // a imagem mudou e ainda não seguiu
    Micros openedAt_{0};
    std::optional<Micros> troubledAt_; // desde quando a captura não abre

    std::thread thread_; // por último: usa os anteriores
};

} // namespace md::win
