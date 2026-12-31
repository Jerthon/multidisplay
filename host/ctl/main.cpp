// Linha de comando do MultiDisplay: envia um pedido ao agente e mostra a resposta.
#include <algorithm>
#include <array>
#include <cstdio>
#include <format>
#include <map>
#include <string>
#include <string_view>

#include <nlohmann/json.hpp>
#ifdef _WIN32
#include <windows.h>
#endif

#include "md/agent/ipc.hpp"

namespace {

using nlohmann::json;

// Nome digitado, pedido que vai ao agente e explicação mostrada na ajuda.
struct Command {
    std::string_view name;
    std::string_view request;
    std::string_view help;
};

constexpr std::string_view kDevices = "aparelhos";

constexpr std::array<Command, 20> kCommands{{
    {kDevices, "state", "lista os aparelhos encontrados e os já pareados"},
    {"conectar", "connect", "conecta um aparelho que está no cabo ou por perto"},
    {"cancelar", "cancel", "desiste de uma conexão que ainda não terminou"},
    {"desconectar", "disconnect", "encerra a sessão de um aparelho"},
    {"parear", "open_pairing", "aceita um aparelho novo pela rede por 60 segundos"},
    {"responder", "answer_pairing", "accepted=true|false"},
    {"funcao", "set_feature", "feature=screen|touch|playback|microphone|camera on=true|false"},
    {"aprovar", "answer_approval", "feature=touch approved=true|false; permitir vale de vez"},
    {"perguntar", "ask_again", "o toque do aparelho volta a pedir permissão"},
    {"parar", "stop_sharing", "desliga e desmarca toque, microfone e câmera em todos"},
    {"perfil", "set_profile", "profile=automatic|reading|fluidity"},
    {"posicao", "arrange", "side=right|left|above|below align=start|center|end scale=1.0 a 3.0"},
    {"testar-som", "test_tone", "toca dois bipes no aparelho"},
    {"metricas", "metrics", "relatório técnico da sessão, sem dados pessoais"},
    {"esquecer", "forget", "desfaz o pareamento com um aparelho"},
    {"ajustar", "set_settings", "networkInterface=... displayName=... usbAutomatic=true|false ..."},
    {"diagnostico", "diagnose", "confere o que este computador oferece"},
    {"estado", "state", "mostra tudo o que o agente sabe, em JSON"},
    {"acompanhar", "subscribe", "mostra cada mudança até ser interrompido"},
    {"encerrar", "quit", "fecha o agente"},
}};

int usage() {
    std::puts("Uso: multidisplayctl <comando> [chave=valor ...]\n");
    for (const Command& command : kCommands) {
        std::fputs(std::format("  {:<14} {}\n", command.name, command.help).c_str(), stdout);
    }
    std::puts(
        "\nCom mais de um aparelho, diga qual com device=<o que \"aparelhos\" mostra na frente>.");
    return 2;
}

std::string situationOf(const json& device) {
    static const std::map<std::string, std::string_view, std::less<>> kSituations{
        {"absent", "fora de alcance"},
        {"switching", "preparando a conexão pelo cabo"},
        {"waiting_app", "abra o MultiDisplay nele e aceite o acesso"},
        {"opening", "conectando"},
        {"connected", "conectado"},
        {"suspended", "parou de responder"},
        {"waiting", "a conexão caiu; tentando de novo"},
        {"no_access", "no cabo, mas o sistema negou o acesso"},
        {"unsupported", "no cabo, mas não aceita a conexão"},
    };
    const auto known = kSituations.find(device.value("status", ""));
    const bool wired = !device.value("port", "").empty();
    std::string text(known != kSituations.end() ? known->second : wired ? "no cabo" : "por perto");
    if (!device.value("paired", false)) text += ", ainda não pareado";
    return text;
}

void listDevices(const json& devices) {
    if (devices.empty()) std::puts("Nenhum aparelho. Ligue um ao cabo ou use \"parear\".");
    for (const json& device : devices) {
        const int number = device.value("number", 0);
        const std::string name = device.value("name", "");
        std::fputs(std::format("  {:<7} {:<28} {}\n",
                               number != 0 ? std::to_string(number) : device.value("key", ""),
                               name.empty() ? "Aparelho Android" : name, situationOf(device))
                       .c_str(),
                   stdout);
    }
}

} // namespace

int main(int argc, char** argv) {
#ifdef _WIN32
    ::SetConsoleOutputCP(CP_UTF8); // o terminal do Windows ainda começa em outra codificação
#endif
    if (argc < 2) return usage();
    const auto command = std::ranges::find(kCommands, std::string_view(argv[1]), &Command::name);
    if (command == kCommands.end()) return usage();
    json request{{"id", 1}, {"command", command->request}};
    for (int i = 2; i < argc; ++i) {
        const std::string_view argument(argv[i]);
        const auto split = argument.find('=');
        if (split == std::string_view::npos) return usage();
        const std::string value(argument.substr(split + 1));
        // Números e verdadeiro/falso mantêm o tipo; o resto é texto.
        json typed = json::parse(value, nullptr, false);
        request[std::string(argument.substr(0, split))] =
            typed.is_number() || typed.is_boolean() ? typed : json(value);
    }
    const auto agent = md::ipc::Client::connect();
    if (!agent || !agent->send(request.dump())) {
        std::fputs("O agente não está em execução. Abra o MultiDisplay.\n", stderr);
        return 1;
    }
    while (const auto message = agent->receive()) {
        const json answer = json::parse(*message, nullptr, false);
        if (answer.contains("event")) {
            std::puts(answer.dump().c_str());
            std::fflush(stdout);
            continue;
        }
        if (!answer.value("ok", false)) {
            std::fprintf(stderr, "Erro: %s\n", answer.value("error", "resposta inválida").c_str());
            return 1;
        }
        if (command->name == kDevices) {
            listDevices(answer["result"]["devices"]);
        } else if (!answer["result"].is_null()) {
            std::puts(answer["result"].dump(2).c_str());
        } else if (command->request == "metrics") {
            std::puts("Nenhuma sessão ativa.");
        }
        std::fflush(stdout);
        if (command->request != "subscribe") return 0;
    }
    return 1;
}
