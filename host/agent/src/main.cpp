// Agente do MultiDisplay: processo da pessoa, sem privilégios e sem janela própria.
#include <cstdio>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "agent.hpp"
#include "md/core/log.hpp"
#include "md/system/vault.hpp"
#include "md/transport/webrtc_transport.hpp"
#include "process.hpp"

namespace {

constexpr const char* kHelp = R"(MultiDisplay Host, agente da sessão.

Uso: multidisplay-agent [opção]
  --depurar        registra detalhes técnicos na saída de erros
  --apagar-chave   remove a identidade do cofre e encerra; os aparelhos terão de parear de novo
  --versao         mostra a versão
  --ajuda          mostra este texto
)";

} // namespace

int main(int argc, char** argv) {
    md::process::prepare();
    for (int i = 1; i < argc; ++i) {
        const std::string_view option(argv[i]);
        if (option == "--depurar") {
            md::log::setLevel(md::log::Level::Debug);
        } else if (option == "--apagar-chave") {
            return md::vault::erase() ? 0 : 1;
        } else if (option == "--versao") {
            std::puts("MultiDisplay " MD_VERSION);
            return 0;
        } else {
            std::fputs(kHelp, stdout);
            return option == "--ajuda" ? 0 : 2;
        }
    }

    std::unique_ptr<md::ipc::Server> server;
    std::unique_ptr<md::Agent> agent;
    std::mutex mutex; // o canal abre antes do agente, que pode esperar o cofre
    std::vector<std::pair<md::ipc::Server::ClientId, std::string>> early;
    server = md::ipc::Server::open([&](md::ipc::Server::ClientId client, std::string message) {
        const std::lock_guard lock(mutex);
        if (agent) {
            agent->handle(client, std::move(message));
        } else if (early.size() < 64) {
            early.emplace_back(client, std::move(message));
        }
    });
    if (!server) return 1;
    {
        auto created = std::make_unique<md::Agent>(server, md::process::requestExit);
        const std::lock_guard lock(mutex);
        agent = std::move(created);
        for (auto& [client, message] : early) agent->handle(client, std::move(message));
    }
    md::log::info("agente", "pronto");

    md::process::waitForExit();
    md::process::limitExit();
    std::unique_ptr<md::Agent> finishing;
    {
        const std::lock_guard lock(mutex);
        finishing = std::move(agent);
    }
    finishing.reset();
    server.reset();
    md::WebRtcTransport::finish();
    md::process::leave();
    return 0;
}
