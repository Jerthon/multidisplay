// Decodificador H.264 do Windows para a câmera do aparelho, com thread própria.
#pragma once

#include <condition_variable>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>

#include "md/core/bytes.hpp"
#include "md/media/pixels.hpp"
#include "md/windows/media_foundation.hpp"

namespace md::win {

class H264Decoder {
  public:
    // Rodam na thread do decodificador. A imagem só vale durante a chamada.
    using Frame = std::function<void(const pixels::Nv12& image)>;

    // Nulo quando o codec não pode ser aberto.
    [[nodiscard]] static std::unique_ptr<H264Decoder> open(const VideoCodec& codec, Frame frame,
                                                           std::function<void()> failed);
    ~H264Decoder(); // depois disto, nada mais é chamado
    H264Decoder(const H264Decoder&) = delete;
    H264Decoder& operator=(const H264Decoder&) = delete;

    // Descarta quando há quadros demais à espera; devolve falso nesse caso.
    bool push(BytesView annexB);

  private:
    H264Decoder(Com<IMFTransform> transform, Frame frame, std::function<void()> failed);
    [[nodiscard]] bool configure();
    // Aceita o tamanho que o vídeo disse ter e prepara a memória para ele.
    [[nodiscard]] bool chooseOutput();
    void run();
    [[nodiscard]] bool decode(Bytes&& accessUnit);
    [[nodiscard]] bool drain();
    void show(IMFSample* sample) const;

    const Com<IMFTransform> transform_;
    const Frame frame_;
    const std::function<void()> failed_;

    std::mutex mutex_;
    std::condition_variable wake_;
    std::deque<Bytes> queue_;
    bool stopping_ = false;

    // Só na thread do decodificador.
    Com<IMFSample> output_; // vazia quando o próprio codec a fornece
    Size stored_;           // o tamanho na memória, que é múltiplo de 16
    MFVideoArea visible_{}; // a parte que é imagem
    Micros time_{0};

    std::thread thread_; // por último: usa os anteriores
};

} // namespace md::win
