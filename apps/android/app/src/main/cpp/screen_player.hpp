// Decodifica a tela recebida direto na superfície da janela. Nenhum quadro passa pela JVM nem pela
// interface, e uma única thread fala com o decodificador.
#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>

#include <android/native_window.h>
#include <media/NdkMediaCodec.h>

#include "md/core/messages.hpp"
#include "md/core/mux.hpp"
#include "md/core/quality.hpp"

namespace md::android {

// Devolve a superfície ao Android quando ninguém mais a usa.
struct WindowRelease {
    void operator()(ANativeWindow* window) const { ANativeWindow_release(window); }
};
using WindowRef = std::unique_ptr<ANativeWindow, WindowRelease>;

// Situação da imagem na superfície. A interface cobre tudo o que não for Visible.
enum class Picture : std::uint8_t { Hidden, Visible, Failed };

class ScreenPlayer {
  public:
    // Situação da imagem, instante em que cada quadro apareceu e pedido de quadro de referência.
    struct Hooks {
        std::function<void(Picture)> picture;
        std::function<void(std::uint64_t captureUs, Micros presented)> presented;
        std::function<void()> keyframeNeeded;
    };

    explicit ScreenPlayer(Hooks hooks);
    ~ScreenPlayer();
    ScreenPlayer(const ScreenPlayer&) = delete;
    ScreenPlayer& operator=(const ScreenPlayer&) = delete;

    // Decodificador preferido, escolhido na interface pelas capacidades declaradas.
    void setDecoder(std::string name);
    void setRefreshRate(float hz) { refreshRate_ = hz; }
    // Só retorna depois que o decodificador soltou a superfície anterior, como o Android exige.
    void setWindow(WindowRef window);
    void configure(const msg::ScreenConfig& config);
    void push(Message&& frame); // thread de rede
    void stop();

  private:
    struct CodecRelease {
        void operator()(AMediaCodec* codec) const { AMediaCodec_delete(codec); }
    };
    using CodecRef = std::unique_ptr<AMediaCodec, CodecRelease>;
    // Quadro decodificado que ainda não foi mostrado.
    struct Output {
        std::int32_t index = 0;
        std::int64_t captureUs = 0;
    };

    void run();
    // Antes do Android 9 o decodificador não avisa quando há algo pronto: outra thread pergunta.
    void poll(AMediaCodec* codec);
    // Solta a trava enquanto fecha e a devolve presa.
    void closeCodec(std::unique_lock<std::mutex>& lock);
    // O quadro traz parâmetros diferentes daqueles com que o decodificador abriu.
    [[nodiscard]] bool outgrown(const Message& frame) const;
    [[nodiscard]] bool ready() const;
    [[nodiscard]] CodecRef open(const Message& first, ANativeWindow* window, Size video,
                                std::int32_t fps, const std::string& name);
    [[nodiscard]] bool feed(const Message& frame, std::int32_t input);
    void show(std::deque<Output> outputs);
    void requestKeyframe();
    void hide(Picture picture = Picture::Hidden);
    void reveal();
    void announce(Picture picture);

    static void onInput(AMediaCodec* codec, void* self, std::int32_t index);
    static void onOutput(AMediaCodec* codec, void* self, std::int32_t index,
                         AMediaCodecBufferInfo* info);
    static void onFormat(AMediaCodec* codec, void* self, AMediaFormat* format);
    static void onError(AMediaCodec* codec, void* self, media_status_t error, std::int32_t action,
                        const char* detail);
    static void onRendered(AMediaCodec* codec, void* self, std::int64_t mediaUs,
                           std::int64_t systemNs);

    const Hooks hooks_;

    std::mutex mutex_;
    std::condition_variable changed_;
    std::condition_variable released_;
    WindowRef window_;
    std::string decoder_;
    Size display_;
    Size video_;
    std::int32_t fps_ = 60;
    bool active_ = false;
    bool waitingKeyframe_ = true;
    bool stopping_ = false;
    std::uint64_t resetsWanted_ = 0;
    std::uint64_t resetsDone_ = 0;
    std::deque<Message> frames_;
    std::deque<std::int32_t> inputs_;
    std::deque<Output> outputs_;

    // Sempre tomada antes de mutex_.
    std::mutex pictureMutex_;
    Picture picture_ = Picture::Hidden;
    std::atomic<Micros::rep> lastRequest_{0};

    std::atomic<float> refreshRate_{60.0F};

    // Só a thread de decodificação usa o que vem abaixo.
    CodecRef codec_;
    Bytes parameters_;           // do vídeo, com que o decodificador abriu
    bool reportsRender_ = false; // o sistema avisa quando cada quadro aparece
    // Antes do Android 9, um quadro entregue sempre vai para a fila do painel. Entregar no máximo um a
    // cada atualização dele impede que ela cresça; o que chega cedo espera, ou cede a vez ao seguinte.
    Micros pace_{0}; // zero entrega na hora
    FrameLimiter panel_;
    std::optional<Output> held_;

    std::atomic<bool> polling_{false};
    std::thread poller_;
    std::thread thread_;
};

} // namespace md::android
