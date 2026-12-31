// Contrato comum ao cabo e à rede local. A sessão não sabe por qual caminho os dados passam.
#pragma once

#include <cstdint>

#include "md/core/bytes.hpp"
#include "md/core/clock.hpp"
#include "md/core/mux.hpp"
#include "md/core/types.hpp"

namespace md {

// Recebe os eventos do transporte, sempre em threads dele. As implementações devem retornar
// rápido e nunca chamar close() de dentro de um evento.
class TransportListener {
  public:
    TransportListener() = default;
    TransportListener(const TransportListener&) = delete;
    TransportListener& operator=(const TransportListener&) = delete;
    virtual ~TransportListener() = default;

    virtual void onTransportReady() = 0;
    virtual void onControl(BytesView data) = 0;
    // O que o par mandou por sendFeedback().
    virtual void onFeedback(BytesView data) = 0;
    virtual void onTouch(BytesView data) = 0;
    virtual void onMedia(Message&& message) = 0;
    // Perda de dependências: o codificador local precisa gerar um quadro de referência.
    virtual void onKeyframeNeeded(StreamId stream) = 0;
    virtual void onTransportClosed(Reason reason) = 0;
};

// Totais acumulados de um fluxo recebido. A sessão calcula a perda pela diferença entre leituras.
struct ReceiveCounters {
    std::uint64_t expected = 0;
    std::uint64_t lost = 0;
    // Tudo o que a rede entregou, inclusive repetições e quadros que não se completaram.
    std::uint64_t bytes = 0;
    Micros queueDelay{0}; // fila que o vídeo encontra no caminho agora
};

// O que a rede mostrou de si, para quem envia não encher a fila do roteador. O que passar disto
// espera no próprio computador ou aparelho, onde não atrasa toque nem voz.
struct LinkLimit {
    std::uint32_t bps = 0; // o máximo que ela leva; zero se nenhum limite apareceu
    Micros drainedAt{0};   // até aqui, o que sair só espera atrás do que já está no caminho
};

// O que um fluxo de vídeo já entregou à rede e quanto esperou antes disso. Vazio no cabo: lá nada
// se perde, e a fila aparece por inteiro para quem recebe.
struct SendStats {
    // Total de pacotes, sem os reenvios. O que o par ainda não contou está no caminho.
    std::uint64_t packets = 0;
    Micros longestWait{0}; // do quadro que mais esperou a vez desde a consulta anterior
};

class Transport {
  public:
    Transport() = default;
    Transport(const Transport&) = delete;
    Transport& operator=(const Transport&) = delete;
    virtual ~Transport() = default;

    // O ouvinte precisa viver até close() retornar.
    virtual void start(TransportListener& listener) = 0;
    // Interrompe tudo. Ao retornar, nenhum outro evento será entregue.
    virtual void close() = 0;

    virtual bool sendControl(BytesView data) = 0;
    // Medidas e sinais de vida, que se repetem várias vezes por segundo. Vão direto para a rede e
    // podem se perder: na fila dos comandos, um pacote perdido seguraria todos os seguintes.
    virtual bool sendFeedback(BytesView data) = 0;
    virtual bool sendTouch(BytesView data, bool droppable) = 0;
    virtual bool sendMedia(Message&& message) = 0;
    // Descarta mídia ainda não enviada de um fluxo que acabou de ser desligado.
    virtual void discard(StreamId stream) = 0;

    // Taxa prevista de um fluxo de vídeo, usada para espaçar os pacotes na rede.
    virtual void setTargetBitrate(StreamId stream, std::uint32_t bps) = 0;
    virtual void setLinkLimit(StreamId stream, LinkLimit limit) = 0;
    // Quanto um dado novo esperaria para sair. Alto, manda pular quadros brutos.
    [[nodiscard]] virtual Micros backlog(StreamId stream) const = 0;
    [[nodiscard]] virtual ReceiveCounters received(StreamId stream) const = 0;
    [[nodiscard]] virtual SendStats takeSendStats(StreamId stream) = 0;
    [[nodiscard]] virtual RouteKind route() const = 0;
};

} // namespace md
