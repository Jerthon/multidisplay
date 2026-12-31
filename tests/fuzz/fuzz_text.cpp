// Textos de fora: QR Code, endereço digitado, nomes, arquivos de configuração e canal local.
#include <cstdlib>
#include <string>
#include <string_view>

#include "md/agent/ipc.hpp"
#include "md/core/messages.hpp"
#include "md/host/settings.hpp"
#include "md/transport/pairing.hpp"
#include "md/transport/trust_store.hpp"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    if (size < 1) return 0;
    const std::string_view text(reinterpret_cast<const char*>(data + 1), size - 1);
    switch (data[0] % 6) {
    case 0:
        if (const auto invite = md::Invite::parse(text)) {
            // Um convite nunca aponta para fora da rede local.
            if (!md::isLocalAddress(invite->host.address)) std::abort();
            if (!md::Invite::parse(invite->toUri())) std::abort();
        }
        break;
    case 1: (void)md::Endpoint::parse(text); break;
    case 2:
        // Limpar duas vezes não pode mudar nada, ou algo teria escapado da primeira.
        if (const std::string clean = md::msg::sanitizeLabel(text);
            md::msg::sanitizeLabel(clean) != clean) {
            std::abort();
        }
        break;
    case 3: {
        const md::HostSettings settings = md::settingsFromJson(text);
        (void)md::settingsFromJson(md::toJson(settings));
        break;
    }
    case 4: {
        std::string saved;
        md::TrustStore store(text, [&saved](const std::string& json) {
            saved = json;
            return true;
        });
        const auto peers = store.list();
        // Um par conhecido mais de uma vez no arquivo só tem a primeira entrada alterada.
        if (peers.size() != 1) break;
        const md::TrustedPeer& peer = peers.front();
        store.decide(peer.id, md::Feature::Screen,
                     [](md::Choice& choice) { choice.allowed = !choice.allowed; });
        const md::TrustStore reopened(saved, [](const std::string&) { return true; });
        for (const md::Feature feature : md::kAllFeatures) {
            // O que se grava é o que se lê: uma permissão não pode surgir nem sumir no caminho.
            if (reopened.choice(peer.id, feature) != store.choice(peer.id, feature)) std::abort();
        }
        break;
    }
    default: {
        std::string buffer(text);
        bool valid = true;
        while (const auto message = md::ipc::unframe(buffer, valid)) {
            if (message->size() > md::ipc::kMaxMessage) std::abort();
        }
    }
    }
    return 0;
}
