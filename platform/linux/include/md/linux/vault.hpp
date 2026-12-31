// Autorizações de tela guardadas no mesmo cofre da identidade (GNOME Keyring ou KWallet), se a pessoa
// quiser: com elas, a tela reabre sem uma nova pergunta.
#pragma once

#include <cstdint>
#include <string>

#include "md/system/vault.hpp"

namespace md::vault {

// A do aparelho deste número. Há uma para a tela com toque e outra para a tela sozinha. Vazia se não
// houver.
[[nodiscard]] std::string screenToken(std::int32_t number, bool withTouch);
// Substitui a anterior; vazia apenas a apaga.
void keepScreenToken(std::int32_t number, bool withTouch, const std::string& token);
void forgetScreenTokens(std::int32_t number);
void forgetScreenTokens(); // de todos os aparelhos

} // namespace md::vault
