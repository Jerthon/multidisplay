// Os aparelhos como as interfaces os mostram: quem está no cabo, quem está por perto e quem já pareou,
// cada um em uma linha só.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "md/host/engine.hpp"
#include "md/usb/usb_host.hpp"

namespace md {

enum class DeviceStatus : std::uint8_t {
    Absent,     // pareado, mas nem no cabo nem por perto
    Available,  // só falta alguém pedir
    Switching,  // no cabo, mudando de modo
    WaitingApp, // no cabo, à espera do aplicativo ou da permissão
    Opening,    // a conexão está a caminho
    Connected,
    Suspended,   // parou de responder há pouco
    Waiting,     // a conexão caiu, e a tela continua reservada
    NoAccess,    // no cabo, sem permissão do sistema
    Unsupported, // no cabo, sem o modo acessório
};
[[nodiscard]] std::string_view toString(DeviceStatus status);
[[nodiscard]] bool inSession(DeviceStatus status);

struct DeviceRow {
    // A impressão digital. De quem ainda não se apresentou só se conhece a porta do cabo.
    std::string key;
    std::string port; // vazia fora do cabo
    std::string name; // vazio quando nem o fabricante deu um
    std::int32_t number = 0;
    DeviceStatus status = DeviceStatus::Absent;
    Reason reason = Reason::None; // por que a última tentativa ou a última sessão terminou
    bool nearby = false;          // com o aplicativo aberto na rede local
    bool paired = false;
    std::int64_t pairedAt = 0;
    bool touchAllowed = false;
    friend bool operator==(const DeviceRow&, const DeviceRow&) = default;
};

// O nome da porta para o motor. O número é o do UsbHost.
[[nodiscard]] std::string portOf(const CableDevice& device);

// Os pareados vêm primeiro, pela ordem dos números, e depois os que só o cabo conhece. Conectar ou
// desconectar não troca ninguém de lugar.
[[nodiscard]] std::vector<DeviceRow> listDevices(const std::vector<TrustedPeer>& trusted,
                                                 const HostSettings& settings,
                                                 const HostSnapshot& snapshot,
                                                 const std::vector<CableDevice>& cable);

} // namespace md
