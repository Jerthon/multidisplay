// Verificações que a pessoa pode repetir. Cada falha diz o que fazer, e não só o que faltou.
#include "md/system/diagnostics.hpp"

#include <format>
#include <optional>

#include <ApplicationServices/ApplicationServices.h>

#include "md/core/clock.hpp"
#include "md/macos/audio.hpp"
#include "md/macos/h264_encoder.hpp"
#include "md/macos/virtual_display.hpp"
#include "md/system/network.hpp"
#include "process.hpp"
#include "screen_access.hpp"

namespace md {
namespace {

constexpr Micros kOpenLimit{5'000'000};

SystemCheck screen() {
    if (!VirtualDisplay::supported()) {
        return {"screen", "Segunda tela", CheckResult::Missing,
                "Esta versão do macOS mudou o modo de criar telas virtuais.",
                "Instale a versão mais nova do MultiDisplay."};
    }
    if (!screenAllowed()) {
        return {
            "screen", "Segunda tela", CheckResult::Missing,
            "Falta a permissão de gravar a tela, que também vale para o som.",
            // O ajuste tem um nome no macOS 13 e outro no 26.
            "Abra Ajustes do Sistema > Privacidade e Segurança > Gravação do Áudio do Sistema e da "
            "Tela (ou Gravação de Tela) e ligue o MultiDisplay. Depois, encerre o MultiDisplay e "
            "abra de novo."};
    }
    return {"screen", "Segunda tela", CheckResult::Ok, "O macOS permite criar e gravar a tela.",
            ""};
}

SystemCheck touch() {
    if (AXIsProcessTrusted() != 0) {
        return {"touch", "Toque", CheckResult::Ok,
                "Um dedo faz o que faria o mouse, e dois rolam a página.", ""};
    }
    return {"touch", "Toque", CheckResult::Missing, "Falta a permissão de controlar o computador.",
            "Abra Ajustes do Sistema > Privacidade e Segurança > Acessibilidade e ligue o "
            "MultiDisplay. A tela funciona sem o toque."};
}

SystemCheck encoder() {
    const std::optional<VideoCodec> found = findEncoder();
    if (!found) {
        return {"encoder", "Envio da imagem", CheckResult::Missing,
                "O macOS não ofereceu nenhum codificador H.264.",
                "Feche outros programas que gravam ou transmitem a tela e verifique de novo."};
    }
    if (!found->hardware) {
        return {"encoder", "Envio da imagem", CheckResult::Warning,
                std::format("{} usa o processador.", found->label), ""};
    }
    return {"encoder", "Envio da imagem", CheckResult::Ok, found->label, ""};
}

SystemCheck microphone() {
    if (const std::optional<AudioCable> cable = findCable()) {
        return {"microphone", "Microfone", CheckResult::Ok,
                std::format("A voz do aparelho chega aos programas pelo microfone \"{}\".",
                            cable->name),
                ""};
    }
    return {"microphone", "Microfone", CheckResult::Warning,
            "O macOS só aceita um microfone novo por um cabo de áudio virtual, e não há nenhum.",
            "Instale o BlackHole 2ch, que é gratuito, e conecte o aparelho de novo."};
}

SystemCheck network() {
    if (lanInterfaces().empty()) {
        return {"network", "Rede local", CheckResult::Warning,
                "Nenhuma placa de rede com endereço local.",
                "Conecte o computador à rede do aparelho ou use o cabo USB."};
    }
    // O macOS não conta a um programa se ele tem esta permissão.
    return {
        "network", "Rede local", CheckResult::Ok,
        "Pronta para conexão e descoberta. Se o aparelho não encontrar este computador, confira se "
        "o MultiDisplay está ligado em Ajustes do Sistema > Privacidade e Segurança > Rede Local.",
        ""};
}

SystemCheck cable() {
    return {"usb", "Cabo USB", CheckResult::Ok,
            "Pronto para aparelhos Android, sem nada a instalar.", ""};
}

} // namespace

std::vector<SystemCheck> diagnoseSystem() {
    return {screen(), touch(), encoder(), microphone(), network(), cable()};
}

bool openDisplaySettings() {
    const pid_t child = startProgram(
        {"/usr/bin/open", "x-apple.systempreferences:com.apple.Displays-Settings.extension"});
    return child >= 0 && endProgram(child, kOpenLimit);
}

} // namespace md
