// Preferências do Host, inclusive as lembradas para cada aparelho.
#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>

#include "md/core/types.hpp"
#include "md/host/platform.hpp"

namespace md {

// O mesmo limite de aparelhos pareados. Também é o maior número que um deles pode ter.
inline constexpr std::int32_t kMaxDevices = 64;

// Orientação da tela virtual. Automática acompanha o aparelho; as demais são a trava de rotação.
enum class Orientation : std::uint8_t { Automatic, Landscape, Portrait };

// Escolhas guardadas para cada aparelho pareado.
struct DevicePreferences {
    QualityProfile profile = QualityProfile::Automatic;
    Orientation orientation = Orientation::Automatic;
    // Vazio até a pessoa escolher ou ajustar a posição pelo sistema.
    std::optional<Placement> placement;
    // A pessoa duplicou a tela deste aparelho pelo Windows. Sem isso, ela nasce estendida.
    bool mirrored = false;
    // Distingue os dispositivos de cada aparelho nos programas, e por isso não muda. Zero: sem número.
    std::int32_t number = 0;
    // Marca que reconhece o aparelho no cabo antes de ele se apresentar. Vazia até a primeira vez.
    std::string cable;
    friend bool operator==(const DevicePreferences&, const DevicePreferences&) = default;
};

// Ajustes deste computador, gravados em arquivo.
struct HostSettings {
    std::string displayName;
    // Pede o toque na mesma autorização da tela, para não precisar recriá-la depois. O toque
    // continua desligado até a pessoa marcá-lo.
    bool touchWithScreen = true;
    // Abre a tela ao conectar um aparelho em que ninguém ainda a ligou ou desligou. Depois disso,
    // vale o que está gravado para ele.
    bool startScreen = true;
    // Deixa a pessoa marcar, na janela do sistema, que a autorização da tela vale para as próximas
    // conexões. Desligado, o sistema pergunta sempre.
    bool rememberScreen = false;
    // Lado menor da tela virtual: 800 (econômica), 1200 (Full HD) ou 1600 (alta resolução).
    std::int32_t maxShortSide = 1200;
    // Interface de rede autorizada. Vazia deixa a rede local desligada.
    std::string networkInterface;
    // Conecta assim que um aparelho é ligado ao cabo. Só vale para os que já se conectaram por ele.
    bool usbAutomatic = false;
    std::map<std::string, DevicePreferences> devices; // pela impressão digital em hexadecimal

    friend bool operator==(const HostSettings&, const HostSettings&) = default;
};

[[nodiscard]] std::string toJson(const HostSettings& settings);
// Valores ausentes ou inválidos ficam com o padrão: um arquivo danificado não impede o uso.
[[nodiscard]] HostSettings settingsFromJson(std::string_view json);

[[nodiscard]] std::string_view toString(Orientation value);
[[nodiscard]] std::optional<Orientation> orientationFromString(std::string_view text);

} // namespace md
