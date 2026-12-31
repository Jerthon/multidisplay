// Cofre de senhas da conta, onde fica a chave privada deste computador.
#pragma once

#include <cstdint>
#include <optional>

#include "md/transport/identity.hpp"

namespace md::vault {

// Com Missing cria-se uma identidade. Com Unavailable a antiga pode existir e não é substituída.
enum class Status : std::uint8_t { Ok, Missing, Unavailable };

// Resultado da leitura. Cofre indisponível é diferente de chave que ainda não existe.
struct Loaded {
    Status status = Status::Unavailable;
    std::optional<Identity> identity;
};

// Pode esperar a pessoa desbloquear o cofre.
[[nodiscard]] Loaded load();
[[nodiscard]] bool store(const Identity& identity);

// Usada na desinstalação: apaga tudo o que o MultiDisplay guardou no cofre e invalida todos os
// pareamentos.
bool erase();

} // namespace md::vault
