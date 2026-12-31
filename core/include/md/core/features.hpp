// Autorização das funções. Reúne em um só lugar a regra de quem pode ligar o quê e quando os
// dados podem passar, para que nenhuma outra parte do código precise decidir isso.
#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <functional>
#include <optional>

#include "md/core/clock.hpp"
#include "md/core/messages.hpp"
#include "md/core/types.hpp"

namespace md {

// Situação de uma função e o motivo dela.
struct FeatureStatus {
    FeatureState state = FeatureState::Unavailable;
    Reason reason = Reason::None;
    std::uint32_t epoch = 0;
    // Uma pessoa a deixou marcada. Uma queda ou uma pausa desligam a função e mantêm a marca, que
    // só sai quando alguém desliga ou recusa.
    bool wanted = false;
    friend bool operator==(const FeatureStatus&, const FeatureStatus&) = default;
};

// Quadro de funções de um dos lados. O dono do recurso guarda a situação oficial; o outro lado
// guarda uma cópia e só pode pedir. Desligar nunca depende do outro lado.
//
// Os métodos rodam no executor da sessão; accepts() pode ser chamado de qualquer thread.
class FeatureBoard {
  public:
    // Para onde vão as decisões: o outro lado e quem usa este quadro.
    struct Hooks {
        std::function<void(const msg::SessionMessage&)> send;
        // Também quando uma pergunta em aberto perde o sentido, mesmo que a situação seja a mesma.
        std::function<void(Feature, FeatureStatus)> changed;
        // O outro lado pediu para ligar algo que pertence a este. Alguém precisa decidir.
        std::function<void(Feature)> approvalNeeded;
    };

    FeatureBoard(Role self, const Clock& clock, Hooks hooks);

    // Declara o que esta máquina consegue oferecer. Vale somente para recursos próprios.
    void setAvailable(Feature feature, bool available, Reason reason = Reason::Unsupported);

    // Marca e liga. Ligar recurso alheio vira pedido.
    void turnOn(Feature feature);
    // Desliga. Só o motivo de uma pessoa tira também a marca, mesmo de uma função em pausa.
    void turnOff(Feature feature, Reason reason = Reason::UserRequest);
    // Muda só a marca: a escolha veio de outra sessão ou ainda espera por algo. Quem tem um pedido
    // em aberto continua esperando a resposta.
    void mark(Feature feature, bool wanted);

    // Resposta da pessoa a approvalNeeded.
    void resolveApproval(Feature feature, bool approved);
    // O sistema operacional negou ou encerrou um recurso próprio. O outro lado recebe o motivo.
    void deny(Feature feature, Reason reason);

    void onMessage(const msg::FeatureRequest& request);
    void onMessage(const msg::FeatureUpdate& update);

    // Apresenta a situação de todos os recursos próprios. Usado assim que o enlace abre.
    void announceAll();

    // Desliga toque, microfone e câmera. Quem usa este quadro decide se e quando o que continua
    // marcado volta.
    void revokeSensitive(Reason reason);
    // Fim da sessão, por qualquer motivo: encerrar a conexão não é desmarcar.
    void closeAll(Reason reason);

    [[nodiscard]] FeatureStatus status(Feature feature) const { return entry(feature).status; }
    [[nodiscard]] bool isOn(Feature feature) const {
        return entry(feature).status.state == FeatureState::On;
    }

    // Porta de dados: só passam os que pertencem à ativação em vigor.
    [[nodiscard]] bool accepts(Feature feature, std::uint32_t epoch) const {
        return gates_[index(feature)].load(std::memory_order_acquire) == gateValue(true, epoch);
    }
    // Época em vigor, ou vazio com a porta fechada. Quem envia marca os dados com ela.
    [[nodiscard]] std::optional<std::uint32_t> openEpoch(Feature feature) const;

  private:
    // Situação de uma função vista deste lado.
    struct Entry {
        FeatureStatus status;
        bool approvalPending = false;
        // A pessoa deste lado desligou um recurso alheio e o dono ainda não confirmou. Uma
        // ativação que já estava a caminho não pode contrariar essa decisão.
        bool refusedHere = false;
        // Impede que pedidos repetidos depois de uma recusa virem insistência.
        Micros quietUntil{0};
    };

    [[nodiscard]] static constexpr std::uint64_t gateValue(bool open, std::uint32_t epoch) {
        return (static_cast<std::uint64_t>(open) << 32U) | epoch;
    }
    [[nodiscard]] Entry& entry(Feature feature) { return entries_[index(feature)]; }
    [[nodiscard]] const Entry& entry(Feature feature) const { return entries_[index(feature)]; }
    [[nodiscard]] bool owns(Feature feature) const { return ownerOf(feature) == self_; }

    void apply(Feature feature, FeatureStatus status);
    // Falso quando não havia nada a mudar.
    bool switchOff(Feature feature, Reason reason, bool wanted);
    void announce(Feature feature);

    Role self_;
    const Clock& clock_;
    Hooks hooks_;
    std::array<Entry, kFeatureCount> entries_{};
    std::array<std::atomic<std::uint64_t>, kFeatureCount> gates_{};
};

} // namespace md
