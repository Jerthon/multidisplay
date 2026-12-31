// Vídeo no Linux, com GStreamer: codifica a saída virtual e decodifica a câmera do aparelho.
#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "md/core/bytes.hpp"
#include "md/core/clock.hpp"
#include "md/core/metrics.hpp"
#include "md/core/quality.hpp"
#include "md/core/types.hpp"
#include "md/core/viewport.hpp"
#include "md/linux/portal.hpp"

typedef struct _GstElement GstElement;
typedef struct _GstBuffer GstBuffer;
typedef struct _GstPad GstPad;
typedef struct _GstPadProbeInfo GstPadProbeInfo;
typedef struct _GstAppSink GstAppSink;

namespace md {

// Elemento de codificação ou decodificação disponível nesta máquina.
struct VideoCodec {
    std::string element;
    std::string label; // para a tela de diagnóstico
    bool hardware = false;
};

// Melhor opção que realmente inicializa. Vazio quando falta um pacote de codec.
[[nodiscard]] std::optional<VideoCodec> findEncoder();
// O codificador produz a amostra do ensaio. Sem ele, basta o decodificador abrir.
[[nodiscard]] std::optional<VideoCodec>
findDecoder(const std::optional<VideoCodec>& encoder = findEncoder());

// O que capturar e como codificar.
struct ScreenEncoding {
    Size display; // tamanho da saída virtual, que acompanha o que for pedido aqui
    Size video;   // tamanho codificado
    std::int32_t fps = 60;
    std::uint32_t bitrate = 0;
};

// Captura a saída virtual e entrega H.264 pronto para envio, sem guardar quadros antigos.
class ScreenEncoder {
  public:
    // Chamados em threads do GStreamer.
    struct Events {
        std::function<void(Bytes&& annexB, Micros captured, bool keyframe)> frame;
        // Consultado antes de cada quadro. Verdadeiro descarta a imagem ainda não codificada.
        std::function<bool()> congested;
        std::function<void()> failed;
        // A última imagem pode ter se perdido: é hora de chamar `refresh()`, em outra thread. Falso
        // adia, e a pergunta se repete. Vazio nos ambientes que não perdem imagens.
        std::function<bool()> refreshNeeded = {};
        // Consultado enquanto a captura abre, retoma ou fecha. Verdadeiro diz que a saída não tem
        // mais uso, e a espera termina.
        std::function<bool()> dismissed = {};
    };

    // Cala os avisos na hora e espera a captura fechar só por um instante.
    struct Close {
        void operator()(ScreenEncoder* encoder) const;
    };
    using Handle = std::unique_ptr<ScreenEncoder, Close>;

    // `source` é o número de série da saída no PipeWire. Nulo quando a captura não pôde ser criada
    // ou não começou.
    [[nodiscard]] static Handle start(const std::string& source, const VideoCodec& codec,
                                      const ScreenEncoding& encoding, Events events);
    ScreenEncoder(const ScreenEncoder&) = delete;
    ScreenEncoder& operator=(const ScreenEncoder&) = delete;

    void setBitrate(std::uint32_t bps);
    // Muda a escala e o ritmo sem recriar a saída virtual.
    void setVideo(Size video, std::int32_t fps);
    void forceKeyframe();
    // Faz o ambiente mandar a tela inteira outra vez e espera por ela um instante.
    enum class Answer : std::uint8_t {
        Stalled, // a captura não voltou a andar, e só resta abri-la de novo
        Pending, // voltou, mas a imagem ainda não veio
        Image,
    };
    [[nodiscard]] Answer refresh();

    // Verdadeiro depois da primeira imagem.
    [[nodiscard]] bool started() const { return delivered_ > 0; }
    // Tempo de codificação dividido pelo intervalo entre quadros.
    [[nodiscard]] double load() const { return load_; }
    [[nodiscard]] const SampleWindow& encodeMs() const { return encodeMs_; }

  private:
    ScreenEncoder(UniqueFd remote, const VideoCodec& codec, Events events);
    ~ScreenEncoder(); // só por `Close`
    void fail();
    [[nodiscard]] bool congested();
    [[nodiscard]] bool hopeless();
    [[nodiscard]] bool askRefresh();
    [[nodiscard]] bool build(const std::string& source, const ScreenEncoding& encoding);
    // Numera o que a captura entregou, para uma imagem repetida ser reconhecida adiante.
    [[nodiscard]] GstBuffer* number(GstBuffer* buffer);
    // Verdadeiro quando a imagem, reconhecida pelo número, deve ser codificada agora.
    [[nodiscard]] bool admit(Micros now, std::uint64_t image);
    void setCeiling();
    void encodingStarted(Micros captured);
    void deliver(GstAppSink* sink);

    const UniqueFd remote_; // o elemento de captura usa uma cópia
    const VideoCodec codec_;
    std::mutex audience_; // garante que nenhum aviso chegue depois de a captura ser dispensada
    Events events_;
    const std::function<void()> failed_ = [this] { fail(); };
    std::atomic<bool> broken_{false};
    GstElement* pipeline_ = nullptr;
    GstElement* source_ = nullptr;
    GstElement* scaler_ = nullptr;
    GstElement* encoder_ = nullptr;
    std::atomic<Micros::rep> frameInterval_{16'666};
    std::atomic<std::uint32_t> bitrate_{0};
    std::uint32_t levelBitrate_ = 0;
    std::atomic<double> load_{0.0};
    SampleWindow encodeMs_;

    // Só na thread da captura: a memória da última imagem e quantas diferentes já vieram.
    const void* imageMemory_ = nullptr;
    std::uint64_t images_ = 0;
    MissedImage missed_;
    GstBuffer* before_ = nullptr;             // a imagem que valia quando outra foi pedida
    std::atomic<std::uint64_t> delivered_{0}; // tudo o que a captura entregou
    std::atomic<std::uint64_t> arrivals_{0};  // só o que veio do ambiente, sem as repetições

    std::mutex mutex_;
    std::map<Micros, Micros> inFlight_; // instante da captura e início da codificação
    FrameLimiter limiter_;
    StillImage still_;
    std::uint64_t admitted_ = 0;
};

// Decodifica a câmera e entrega quadros I420 em tamanho e orientação fixos.
class CameraDecoder {
  public:
    using Frame = std::function<void(std::span<const std::uint8_t> i420)>;

    [[nodiscard]] static std::unique_ptr<CameraDecoder>
    start(const VideoCodec& codec, Size output, Frame frame, std::function<void()> failed);
    ~CameraDecoder();
    CameraDecoder(const CameraDecoder&) = delete;
    CameraDecoder& operator=(const CameraDecoder&) = delete;

    // Descarta quando há quadros demais à espera; devolve falso nesse caso.
    bool push(BytesView annexB);
    void setRotation(Rotation rotation);

  private:
    explicit CameraDecoder(Frame frame, std::function<void()> failed)
        : frame_(std::move(frame)), failed_(std::move(failed)) {}
    [[nodiscard]] bool build(const VideoCodec& codec, Size output);

    const Frame frame_;
    const std::function<void()> failed_;
    GstElement* pipeline_ = nullptr;
    GstElement* source_ = nullptr;
    GstElement* rotator_ = nullptr;
};

} // namespace md
