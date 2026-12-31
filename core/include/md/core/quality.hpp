// Adaptação de vídeo (seção 8.3 do PRD). Dois laços: a taxa reage em décimos de segundo para não
// acumular atraso; resolução e fps mudam em degraus, com histerese, para a imagem não oscilar.
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>
#include <vector>

#include "md/core/clock.hpp"
#include "md/core/clock_sync.hpp"
#include "md/core/messages.hpp"
#include "md/core/transport.hpp"
#include "md/core/types.hpp"

namespace md {

// Degrau de qualidade. As taxas são frações da taxa de referência do fluxo.
struct VideoLevel {
    double scale = 1.0;
    std::int32_t fps = 60;
    double maxRate = 1.0;
    double minRate = 0.5;
};

// O que o codificador deve produzir agora.
struct VideoTarget {
    std::int32_t level = 0;
    Size video;
    std::int32_t fps = 60;
    std::uint32_t bitrate = 0;
    Reason cause = Reason::None;
    friend bool operator==(const VideoTarget&, const VideoTarget&) = default;
};

// Condições observadas até a última medição.
struct LinkSample {
    double lossRatio = 0.0; // recente, com pacotes suficientes para o número valer
    double burstLoss = 0.0; // só desde a medição anterior
    Micros queueDelay{0};
    double receivedBps = 0.0;
    double sentBps = 0.0;
    double inFlight = 0.0; // bytes que já saíram e ainda não chegaram, quase todos na fila
    bool silent = false;   // nada chegou desde a medição anterior
    bool stalled = false;  // faltaram relatórios no período: a média mistura o antes e o depois
    Micros sendWait{0};    // do quadro que mais esperou aqui mesmo, antes de sair
    // Tempo de codificação dividido pelo intervalo entre quadros. Acima de 1 não há como manter.
    double encodeLoad = 0.0;
};

// Transforma os totais de relatórios seguidos em perda e vazão recentes. A carga do codificador só
// quem envia conhece, e fica por conta dele.
class LinkMeter {
  public:
    // `sentBytes` e `sent` valem para o momento em que o relatório chegou. Vazio quando ele se
    // atrasou no caminho e outro mais novo já passou por aqui.
    [[nodiscard]] std::optional<LinkSample> add(const msg::ReceiverReport& report,
                                                std::uint64_t sentBytes, const SendStats& sent);

  private:
    // Um relatório e o que já tinha saído daqui quando ele chegou.
    struct Entry {
        msg::ReceiverReport report;
        std::uint64_t sent = 0;
        bool silent = false;
    };

    std::deque<Entry> history_;
    // Entre o que saiu e o que o par conta há uma diferença fixa, a dos pacotes perdidos antes do
    // primeiro que chegou. O menor valor recente a revela.
    SlidingMinimum offset_{Micros{10'000'000}};
};

// Escada da tela conforme o perfil escolhido: Leitura preserva pixels, Fluidez preserva fps. Nenhum
// degrau passa da taxa do painel: o excedente não apareceria e viraria fila no aparelho.
[[nodiscard]] std::vector<VideoLevel> screenLevels(QualityProfile profile,
                                                   std::int32_t panelHz = 60);
// Escada da webcam: 1080p, 720p, 540p e 480p, a partir do máximo escolhido.
[[nodiscard]] std::vector<VideoLevel> cameraLevels(std::int32_t maxHeight);

// Taxa inicial para uma imagem, calibrada pelas faixas da seção 8.1.
[[nodiscard]] std::uint32_t referenceBitrate(Size video, std::int32_t fps, RouteKind route);

// Limita os quadros pela média. Com a máquina ocupada, o compositor entrega um quadro atrasado e o
// seguinte no horário; exigir um intervalo entre os dois descartaria o segundo à toa.
class FrameLimiter {
  public:
    [[nodiscard]] bool ready(Micros now, Micros interval) const { return now >= opens(interval); }
    // Quando o próximo quadro poderá passar.
    [[nodiscard]] Micros opens(Micros interval) const { return due_ - interval; }
    // Conta um quadro que passou.
    void take(Micros now, Micros interval) { due_ = std::max(due_, now) + interval; }

  private:
    Micros due_{0};
};

// Decide quando devolver ao codificador uma imagem que não mudou: em ritmo cheio enquanto ela ainda
// tem nitidez a recuperar, e só de vez em quando depois, para o fluxo continuar vivo.
class StillImage {
  public:
    // Uma imagem nova, ou a mesma outra vez, seguiu para o codificador.
    void changed(Micros now) { changedAt_ = sentAt_ = now; }
    void repeated(Micros now) { sentAt_ = now; }
    // Um quadro saiu do codificador. Um tamanho perto da parte dele na taxa, `share`, indica que
    // faltou espaço e que a imagem perdeu nitidez.
    void encoded(Micros now, std::size_t bytes, std::size_t share);
    // Há algo a enviar mesmo sem imagem nova, como um quadro de referência pedido pelo outro lado.
    void hurry() { sentAt_ = Micros{0}; }
    [[nodiscard]] bool repeatDue(Micros now) const;

  private:
    Micros changedAt_{0};
    Micros sentAt_{0};
    Micros refineUntil_{0};
};

// Percebe quando a última mudança da tela pode ter se perdido antes de ser lida, e diz a hora de
// pedir a imagem outra vez. Só um atraso de quem lê perde imagens; sem ele, nada é pedido.
class MissedImage {
  public:
    // A captura entregou uma imagem nova ou, na falta dela, repetiu a anterior.
    void delivered(Micros now, bool fresh);
    [[nodiscard]] bool due(Micros now) const;
    // O pedido saiu. A resposta é a próxima imagem nova.
    void asked(Micros now);

  private:
    std::optional<Micros> deliveredAt_;
    Micros quietSince_{0};
    Micros calmSince_{0};
    bool doubt_ = false;
    int unanswered_ = 0;
};

// Escolhe a taxa e o degrau de um fluxo de vídeo a partir do que o receptor relata.
class VideoQualityController {
  public:
    VideoQualityController(Size display, std::uint32_t referenceBps,
                           std::vector<VideoLevel> levels);

    // Processa uma medição. Verdadeiro quando `target()` mudou.
    bool update(Micros now, const LinkSample& sample);
    // Nem todo codificador consegue obedecer à taxa pedida: é isto que segura o excesso.
    [[nodiscard]] LinkLimit limit() const;
    // Temperatura do aparelho, na escala do Android. Impõe um degrau mínimo.
    bool setThermal(Micros now, std::int32_t status);
    // Recomeça com outra geometria ou perfil.
    void reconfigure(Size display, std::uint32_t referenceBps, std::vector<VideoLevel> levels);

    [[nodiscard]] const VideoTarget& target() const { return target_; }

  private:
    void measureCapacity(Micros now, double elapsed, bool saturated, const LinkSample& sample);
    void holdUntilDrained(Micros now, bool begin, const LinkSample& sample);
    void adjustRate(Micros now, double elapsed, const LinkSample& sample);
    void stepDown(Micros now, Reason cause);
    void stepUp(Micros now);
    bool publish();
    [[nodiscard]] const VideoLevel& level() const {
        return levels_[static_cast<std::size_t>(level_)];
    }
    [[nodiscard]] std::int32_t lastLevel() const {
        return static_cast<std::int32_t>(levels_.size()) - 1;
    }
    [[nodiscard]] std::int32_t thermalFloor() const;
    [[nodiscard]] bool crowded(Micros now) const;
    [[nodiscard]] bool inDoubt() const;
    [[nodiscard]] double floorRate() const;
    // O que pedir ao codificador: a taxa desejada ou, com um limite em dúvida, o que cabe nele.
    [[nodiscard]] double usableRate(Micros now) const;

    Size display_;
    double referenceBps_;
    std::vector<VideoLevel> levels_;
    std::int32_t level_ = 0;
    std::int32_t thermal_ = 0;
    double rate_;              // a desejada: um limite em dúvida não a desfaz
    double steadyShare_ = 1.0; // parte da taxa do degrau em uso, na média do último segundo
    bool reduced_ = false;     // taxa baixa o bastante, há tempo bastante, para virar aviso
    Reason cause_ = Reason::None;
    Micros updatedAt_{0};
    Micros settledAt_{0}; // até aqui, as medidas ainda não mostram o efeito do último corte
    std::optional<Micros> chokedSince_; // desde quando chega menos do que sai
    Micros queuedAt_{0};
    std::optional<Micros> limitedSince_; // desde quando a capacidade medida é menor que a taxa
    bool onTrial_ = false;               // o limite atual está sendo posto à prova
    std::size_t failedTrials_ = 0;
    Micros drainedAt_{0};
    Micros holdLimit_{0};
    double capacity_ = 0.0;
    bool queued_ = false; // havia fila na última medida
    Micros saturatedAt_{0};
    std::optional<Micros> crowdedAt_; // quando um quadro esperou demais para sair daqui
    std::optional<Micros> pressuredSince_;
    std::optional<Micros> stableSince_;
    std::optional<Micros> steppedUpAt_; // só enquanto o degrau novo não se provou
    // Ocupação do codificador: agora, na última subida, e na que ele não aguentou.
    double load_ = 0.0;
    double triedLoad_ = 0.0;
    std::optional<double> refusedLoad_;
    Micros recoveryHold_;
    VideoTarget target_;
};

} // namespace md
