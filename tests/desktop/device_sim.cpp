// Aparelho simulado de linha de comando, para ensaiar o agente de verdade. Recebe pedidos pela
// entrada padrão e escreve uma linha JSON com a situação a cada pedido "estado".
#include <cstdio>
#include <iostream>
#include <sstream>
#include <string>

#include "simulated_device.hpp"

using namespace md;
using namespace md::test;

int main(int argc, char** argv) {
    const auto decoder = findDecoder();
    if (!decoder) return 1;
    SimulatedDevice device(*decoder);
    if (argc > 1) device.engine().setDisplayName(argv[1]);
    for (std::string line; std::getline(std::cin, line);) {
        std::istringstream words(line);
        std::string command;
        std::string argument;
        words >> command >> argument;
        if (command == "conectar") {
            // Convite do QR Code, ou endereço para a conferência numérica.
            if (const auto invite = Invite::parse(argument)) {
                device.engine().connect(*invite);
            } else if (const auto host = Endpoint::parse(argument)) {
                device.engine().connect(*host, true);
            }
        } else if (command == "esperar") {
            // Avisa ao PC pareado que está por perto, ou deixa de avisar.
            std::vector<KnownHost> hosts;
            const auto address = Endpoint::parse(argument);
            for (const TrustedPeer& host : device.engine().trustedHosts()) {
                if (address) hosts.push_back({host.id, *address});
            }
            device.engine().standBy(std::move(hosts));
        } else if (command == "aceitar") {
            device.engine().answerPairing(true);
        } else if (command == "aprovar") {
            device.engine().answerApproval(*featureFromString(argument), true);
        } else if (command == "ligar") {
            device.engine().setFeature(*featureFromString(argument), true);
        } else if (command == "toque") {
            device.engine().touch({{1, TouchPhase::Down, {400, 250}}});
            std::this_thread::sleep_for(Millis{60});
            device.engine().touch({{1, TouchPhase::Up, {400, 250}}});
        } else if (command == "sair") {
            device.engine().disconnect();
        } else if (command == "estado") {
            std::string state;
            device.change([&] { state = toJson(device.snapshot); });
            std::printf(
                "{\"frames\":%d,\"window\":%s,\"windowFrames\":%d,\"tone\":%.1f,\"state\":%s}\n",
                device.decodedFrames.load(), device.seesTestWindow() ? "true" : "false",
                device.windowFrames.load(), frequencyOf(device.takeHeard()), state.c_str());
            std::fflush(stdout);
        }
    }
    return 0;
}
