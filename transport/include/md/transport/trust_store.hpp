// Pares em que esta instalação confia. Guarda a impressão digital, o nome escolhido, a data e o que
// uma pessoa decidiu sobre cada função.
#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "md/core/types.hpp"
#include "md/transport/identity.hpp"

namespace md {

// Decisão sobre uma função para um par. Só o lado dono da função a guarda.
struct Choice {
    std::optional<bool> wanted; // como a pessoa a deixou; vazio enquanto ninguém escolheu
    bool allowed = false;       // o par já teve permissão e pode ligá-la sem perguntar de novo
    friend bool operator==(const Choice&, const Choice&) = default;
};

// Par confirmado por uma pessoa.
struct TrustedPeer {
    Fingerprint id{};
    std::string name;
    std::int64_t pairedAt = 0; // segundos desde 1970
    std::array<Choice, kFeatureCount> choices{};
};

// Seguro para uso em qualquer thread.
class TrustStore {
  public:
    // Grava o conteúdo atualizado. Falso desfaz a alteração em memória.
    using Save = std::function<bool(const std::string& json)>;

    // Entradas ilegíveis são ignoradas: o pior caso é precisar parear de novo.
    TrustStore(std::string_view json, Save save);

    [[nodiscard]] bool contains(const Fingerprint& id) const;
    // Parear de novo é um acordo novo: as decisões anteriores não passam para ele.
    [[nodiscard]] bool add(const Fingerprint& id, const std::string& name);
    [[nodiscard]] bool remove(const Fingerprint& id);
    // De um desconhecido, nenhuma decisão.
    [[nodiscard]] Choice choice(const Fingerprint& id, Feature feature) const;
    // Vale já, mesmo se a gravação falhar: retirar uma permissão não pode depender do disco.
    void decide(const Fingerprint& id, Feature feature, const std::function<void(Choice&)>& change);
    [[nodiscard]] std::vector<TrustedPeer> list() const;

  private:
    [[nodiscard]] bool commit(std::vector<TrustedPeer> next);

    mutable std::mutex mutex_;
    std::vector<TrustedPeer> peers_;
    Save save_;
};

} // namespace md
