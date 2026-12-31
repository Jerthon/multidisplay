// O driver das telas no Windows. Ele vem pronto e assinado do projeto Virtual Display Driver.
#pragma once

#include <filesystem>

namespace md::win::driver {

// Entrega o driver ao Windows, que na primeira vez pergunta à pessoa se confia em quem o assinou. Falso
// quando ela recusa ou quando ninguém pode responder.
[[nodiscard]] bool add(const std::filesystem::path& file);

// Retira o driver e as telas que o Windows ainda lembra. Um driver que já existia antes do MultiDisplay
// é de outro programa, e fica.
[[nodiscard]] bool remove();

} // namespace md::win::driver
