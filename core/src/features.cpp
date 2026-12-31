// Consentimento de cada função: o dono decide, e o outro lado só pode pedir.
#include "md/core/features.hpp"

#include <utility>

namespace md {
namespace {

constexpr Micros kQuietAfterDenial{10'000'000};

// Motivos que são a decisão de uma pessoa. Os demais interrompem a função, e ela pode voltar.
bool isRefusal(Reason reason) {
    return reason == Reason::UserRequest || reason == Reason::PermissionDenied;
}

// Até a 0.1.3, o dono não dizia se a função continua marcada. Um pedido que ele não atendeu não
// chegou a marcá-la.
bool guessWanted(const FeatureStatus& before, const msg::FeatureUpdate& update) {
    if (update.state == FeatureState::On) return true;
    return before.wanted && before.state != FeatureState::Requested && !isRefusal(update.reason);
}

} // namespace

FeatureBoard::FeatureBoard(Role self, const Clock& clock, Hooks hooks)
    : self_(self), clock_(clock), hooks_(std::move(hooks)) {}

std::optional<std::uint32_t> FeatureBoard::openEpoch(Feature feature) const {
    const std::uint64_t gate = gates_[index(feature)].load(std::memory_order_acquire);
    if (gate >> 32U == 0) return std::nullopt;
    return static_cast<std::uint32_t>(gate);
}

void FeatureBoard::apply(Feature feature, FeatureStatus status) {
    Entry& current = entry(feature);
    // Uma pergunta que deixa de valer também é uma mudança: ela precisa sair da tela.
    const bool settled = std::exchange(current.approvalPending, false);
    const bool changed = settled || current.status != status;
    current.status = status;
    // A porta muda antes dos avisos: ao desligar, nada mais passa quando os outros souberem.
    gates_[index(feature)].store(gateValue(status.state == FeatureState::On, status.epoch),
                                 std::memory_order_release);
    // O par sabe primeiro: o que este lado mandar ao ligar precisa achar a porta de lá aberta.
    if (owns(feature)) announce(feature);
    if (changed && hooks_.changed) hooks_.changed(feature, status);
}

void FeatureBoard::announce(Feature feature) {
    const FeatureStatus& status = entry(feature).status;
    hooks_.send(
        msg::FeatureUpdate{feature, status.state, status.reason, status.epoch, status.wanted});
}

void FeatureBoard::announceAll() {
    for (const Feature feature : kAllFeatures) {
        if (owns(feature)) announce(feature);
    }
}

void FeatureBoard::setAvailable(Feature feature, bool available, Reason reason) {
    if (!owns(feature)) return;
    Entry& current = entry(feature);
    const bool wasAvailable = current.status.state != FeatureState::Unavailable;
    if (available == wasAvailable) return;
    apply(feature,
          {available ? FeatureState::Off : FeatureState::Unavailable,
           available ? Reason::None : reason, current.status.epoch, current.status.wanted});
}

void FeatureBoard::turnOn(Feature feature) {
    Entry& current = entry(feature);
    if (current.status.state == FeatureState::Unavailable ||
        current.status.state == FeatureState::On) {
        return;
    }
    if (!owns(feature)) {
        current.refusedHere = false;
        apply(feature, {FeatureState::Requested, Reason::None, current.status.epoch, true});
        hooks_.send(msg::FeatureRequest{feature, true});
        return;
    }
    apply(feature, {FeatureState::On, Reason::None, current.status.epoch + 1, true});
}

bool FeatureBoard::switchOff(Feature feature, Reason reason, bool wanted) {
    const Entry& current = entry(feature);
    const FeatureStatus& now = current.status;
    // Quem pediu e ainda espera também recebe a resposta, ou esperaria para sempre.
    const bool settled =
        now.state == FeatureState::Off && now.wanted == wanted && !current.approvalPending;
    if (settled || now.state == FeatureState::Unavailable) return false;
    apply(feature, {FeatureState::Off, reason, now.epoch, wanted});
    return true;
}

void FeatureBoard::turnOff(Feature feature, Reason reason) {
    // Vale já para este lado, mesmo que o dono seja o outro e a mensagem ainda esteja a caminho.
    const bool wanted = status(feature).wanted && !isRefusal(reason);
    if (!switchOff(feature, reason, wanted) || owns(feature)) return;
    entry(feature).refusedHere = true;
    hooks_.send(msg::FeatureRequest{feature, false, reason});
}

void FeatureBoard::mark(Feature feature, bool wanted) {
    Entry& current = entry(feature);
    FeatureStatus next = current.status;
    next.wanted = wanted;
    // O motivo de antes não explica uma escolha nova.
    if (wanted && next.state == FeatureState::Off) next.reason = Reason::None;
    if (std::exchange(current.status, next) == next) return;
    if (owns(feature) && !current.approvalPending) announce(feature);
    if (hooks_.changed) hooks_.changed(feature, next);
}

void FeatureBoard::resolveApproval(Feature feature, bool approved) {
    if (!owns(feature) || !entry(feature).approvalPending) return;
    approved ? turnOn(feature) : deny(feature, Reason::PermissionDenied);
}

void FeatureBoard::deny(Feature feature, Reason reason) {
    Entry& current = entry(feature);
    if (!owns(feature) || current.status.state == FeatureState::Unavailable) return;
    if (reason == Reason::PermissionDenied) current.quietUntil = clock_.now() + kQuietAfterDenial;
    apply(feature, {FeatureState::Off, reason, current.status.epoch,
                    current.status.wanted && !isRefusal(reason)});
}

void FeatureBoard::onMessage(const msg::FeatureRequest& request) {
    // Só o dono responde a pedidos. Um par confuso ou hostil não liga nada por engano.
    if (!owns(request.feature)) return;
    Entry& current = entry(request.feature);

    if (!request.enable) {
        // Responde mesmo já estando desligado: a confirmação libera o bloqueio do outro lado.
        const bool wanted = current.status.wanted && !isRefusal(request.reason);
        if (!switchOff(request.feature, request.reason, wanted)) announce(request.feature);
        return;
    }
    if (current.status.state != FeatureState::Off || clock_.now() < current.quietUntil) {
        announce(request.feature);
        return;
    }
    if (current.approvalPending) return;
    current.approvalPending = true;
    if (hooks_.approvalNeeded) hooks_.approvalNeeded(request.feature);
}

void FeatureBoard::onMessage(const msg::FeatureUpdate& update) {
    if (owns(update.feature)) return;
    Entry& current = entry(update.feature);
    const bool wanted = update.wanted.value_or(guessWanted(current.status, update));
    if (update.state == FeatureState::On) {
        // Uma época já usada jamais é reaberta: dados antigos dela ainda podem estar em trânsito.
        if (current.refusedHere || update.epoch <= current.status.epoch) return;
    } else if (current.refusedHere && !current.status.wanted && wanted) {
        // Saiu de lá antes de o dono saber que a função foi desmarcada aqui. Aceitar este aviso
        // deixaria passar também uma ativação que venha logo atrás dele.
        return;
    } else {
        current.refusedHere = false;
    }
    apply(update.feature, {update.state, update.reason, update.epoch, wanted});
}

void FeatureBoard::revokeSensitive(Reason reason) {
    for (const Feature feature : kAllFeatures) {
        if (isSensitive(feature)) turnOff(feature, reason);
    }
}

void FeatureBoard::closeAll(Reason reason) {
    for (const Feature feature : kAllFeatures) switchOff(feature, reason, status(feature).wanted);
}

} // namespace md
