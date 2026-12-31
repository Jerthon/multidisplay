// As vagas de sessão, uma por aparelho. As threads de conexão as consultam antes de aceitar alguém,
// para que um aparelho recusado nunca interfira nos que já estão conectados.
#pragma once

#include <cstddef>
#include <map>
#include <mutex>
#include <set>

#include "md/core/types.hpp"
#include "md/host/platform.hpp"
#include "md/transport/identity.hpp"

namespace md {

class Admission {
  public:
    // Cada tela ocupa a placa de vídeo, a rede e a área de trabalho. Acima disto, todas piorariam.
    static constexpr std::size_t kSeats = 4;

    // None reserva a vaga até settle() ou cancel(). Outro valor é o motivo da recusa.
    [[nodiscard]] Reason reserve(const Fingerprint& peer, bool resume) {
        const std::lock_guard lock(mutex_);
        if (barred(peer)) return Reason::Locked;
        // Voltar sozinho só vale para quem perdeu o sinal. Se alguém encerrou a sessão no PC, ou se
        // o agente não se lembra dela, é preciso uma ação da pessoa.
        if (resume && !inUse(peer) && !expired_.contains(peer)) return Reason::UserRequest;
        if (!seats_.contains(peer) && seats_.size() >= kSeats) return Reason::Busy;
        ++seats_[peer].pending;
        return Reason::None;
    }
    // A conexão que reservou a vaga não chegou a virar sessão.
    void cancel(const Fingerprint& peer) {
        const std::lock_guard lock(mutex_);
        --seats_[peer].pending;
        vacate(peer);
    }
    // A reserva virou sessão.
    void settle(const Fingerprint& peer) {
        const std::lock_guard lock(mutex_);
        --seats_[peer].pending;
        seats_[peer].inUse = true;
        expired_.erase(peer);
    }
    // Fim da sessão. Com mayReturn, só o prazo de retorno passou: ninguém pediu para encerrar.
    void release(const Fingerprint& peer, bool mayReturn) {
        const std::lock_guard lock(mutex_);
        mayReturn ? (void)expired_.insert(peer) : (void)expired_.erase(peer);
        seats_[peer].inUse = false;
        vacate(peer);
    }
    void setPresence(Presence presence) {
        const std::lock_guard lock(mutex_);
        presence_ = presence;
    }
    // Este aparelho não entra mais, nem que já tenha reservado a vaga.
    [[nodiscard]] bool closed(const Fingerprint& peer) {
        const std::lock_guard lock(mutex_);
        return barred(peer);
    }

  private:
    struct Seat {
        int pending = 0; // conexões do mesmo aparelho que ainda se apresentam
        bool inUse = false;
    };

    [[nodiscard]] bool inUse(const Fingerprint& peer) const {
        const auto seat = seats_.find(peer);
        return seat != seats_.end() && seat->second.inUse;
    }
    // Sem alguém diante do PC, nada começa. Atrás da tela de bloqueio, continua só quem já estava.
    [[nodiscard]] bool barred(const Fingerprint& peer) const {
        return presence_ == Presence::Away || (presence_ == Presence::Locked && !inUse(peer));
    }
    void vacate(const Fingerprint& peer) {
        const Seat& seat = seats_[peer];
        if (!seat.inUse && seat.pending == 0) seats_.erase(peer);
    }

    std::mutex mutex_;
    std::map<Fingerprint, Seat> seats_;
    std::set<Fingerprint> expired_; // perderam o sinal e podem voltar sozinhos
    Presence presence_ = Presence::Here;
};

} // namespace md
