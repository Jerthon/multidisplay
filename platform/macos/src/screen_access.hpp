// A permissão de gravar a tela, que no macOS também vale para o som do computador.
#pragma once

#include <atomic>
#include <cstdint>
#include <memory>

namespace md {

enum class ScreenAccess : std::uint8_t {
    Asked, // a pessoa ainda não respondeu
    Granted,
    Refused,
    Failed, // o serviço de captura do macOS não funcionou
};

// Falso enquanto a pessoa não permitir a gravação nos ajustes do sistema. Não pergunta nada.
[[nodiscard]] bool screenAllowed();
// Pede a permissão e devolve onde a resposta vai aparecer. Mesmo já permitido, o macOS confirma de tempos
// em tempos com uma janela, que a pessoa responde quando quiser.
[[nodiscard]] std::shared_ptr<const std::atomic<ScreenAccess>> askScreenAccess();

} // namespace md
