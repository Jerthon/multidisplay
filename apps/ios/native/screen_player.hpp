// Mostra a tela recebida pela camada de vídeo do sistema, que a decodifica no hardware. Nenhum quadro passa
// pelo Swift nem pela thread principal, e uma única fila fala com a camada.
#pragma once

#include <atomic>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <vector>

#import <AVFoundation/AVFoundation.h>

#include "cf_ref.hpp"
#include "md/core/clock.hpp"
#include "md/core/messages.hpp"
#include "md/core/mux.hpp"

namespace md::ios {

// Situação da imagem na camada, na ordem de MDPicture. A interface cobre tudo o que não for Visible.
enum class Picture : std::uint8_t { Hidden, Visible, Failed };

class ScreenPlayer {
  public:
    // Situação da imagem, instante em que cada quadro foi entregue e pedido de quadro de referência.
    struct Hooks {
        std::function<void(Picture)> picture;
        std::function<void(std::uint64_t captureUs, Micros presented)> presented;
        std::function<void()> keyframeNeeded;
    };

    explicit ScreenPlayer(Hooks hooks);
    ~ScreenPlayer();
    ScreenPlayer(const ScreenPlayer&) = delete;
    ScreenPlayer& operator=(const ScreenPlayer&) = delete;

    // Nulo solta a camada. Na thread principal.
    void setLayer(AVSampleBufferDisplayLayer* layer);
    void configure(const msg::ScreenConfig& config);
    void push(Message&& frame); // thread de rede
    void stop();
    // Solta a camada e espera a fila terminar. Depois disso, nada mais é mostrado.
    void close();

  private:
    // Quem recebe os quadros: a própria camada ou, a partir do iOS 17, o objeto dela feito para outras threads.
    using Output = id<AVQueuedSampleBufferRendering>;

    // Exige a trava. O que já saiu da fila deixa de valer.
    void restart();
    void removeImage(Output output);
    // ---- Na fila de exibição ----
    void cleared(std::uint64_t turn);
    void showNext();
    [[nodiscard]] bool describe(const Message& keyframe);
    void failed(Output output);
    // Esvazia a camada e pede um quadro de referência, por onde tudo recomeça.
    void recover(Output output);
    void requestIfWaiting();
    // ---- Em qualquer thread ----
    void requestKeyframe();
    void hide(Picture picture = Picture::Hidden);
    void reveal(std::uint64_t round);
    void announce(Picture picture);

    const Hooks hooks_;
    const dispatch_queue_t queue_;
    id<NSObject> failureObserver_ = nil; // só a thread principal

    std::mutex mutex_;
    Output output_ = nil;
    Size display_;
    bool active_ = false;
    bool waitingKeyframe_ = true;
    bool stale_ = false; // a camada ainda guarda quadros de antes de um descarte
    std::uint64_t round_ = 0;
    std::uint64_t clearings_ = 0;
    std::uint64_t clearing_ = 0; // a limpeza que os quadros esperam; zero quando nenhuma
    std::deque<Message> frames_;
    int failures_ = 0;
    Micros lastFailure_{0};

    // Sempre tomada antes de mutex_.
    std::mutex pictureMutex_;
    Picture picture_ = Picture::Hidden;
    std::atomic<Micros::rep> lastRequest_{0};

    // Só a fila de exibição usa o que vem abaixo.
    CfRef<CMVideoFormatDescriptionRef> format_;
    std::vector<Bytes> parameters_; // com que `format_` foi feito
    int behind_ = 0;                // quadros seguidos entregues com a camada cheia

    // Quem chega atrasado à fila confere se este objeto ainda existe.
    std::shared_ptr<void> alive_ = std::make_shared<char>();
};

} // namespace md::ios
