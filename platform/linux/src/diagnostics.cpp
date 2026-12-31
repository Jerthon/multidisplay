// Verificações que a pessoa pode repetir. Cada falha diz o que fazer, e não só o que faltou.
#include "md/system/diagnostics.hpp"

#include <cstdlib>
#include <filesystem>
#include <format>
#include <optional>
#include <string_view>

#include <unistd.h>

#include "desktop.hpp"
#include "loopback.hpp"
#include "md/linux/network.hpp"
#include "md/linux/pipewire_nodes.hpp"
#include "md/linux/portal.hpp"
#include "md/linux/video.hpp"
#include "process.hpp"

namespace md {
namespace {

std::string environment(const char* name) {
    const char* value = std::getenv(name);
    return value != nullptr ? value : "";
}

// Começar o portal pode levar alguns segundos, e aqui vale a pena esperar.
constexpr Micros kPortalPatience{5'000'000};

SystemCheck graphics(const std::optional<PortalSupport>& portal) {
    SystemCheck check{"screen", "Segunda tela", CheckResult::Ok, "", ""};
    const std::string session = environment("XDG_SESSION_TYPE");
    const std::string desktop = environment("XDG_CURRENT_DESKTOP");
    if (session != "wayland") {
        check.result = CheckResult::Missing;
        check.detail = "A sessão atual não usa Wayland.";
        check.fix = "Saia da conta e escolha uma sessão Wayland na tela de entrada.";
    } else if (!portal) {
        check.result = CheckResult::Missing;
        check.detail = "O serviço de telas do sistema (xdg-desktop-portal) não está respondendo.";
        check.fix = "Espere um minuto e verifique de novo. Se continuar, saia da conta e entre "
                    "outra vez.";
    } else if (!portal->virtualScreen) {
        check.result = CheckResult::Missing;
        check.detail = std::format("O ambiente {} não oferece telas virtuais.", desktop);
        check.fix = "Atualize o ambiente e o pacote xdg-desktop-portal correspondente.";
    } else {
        check.detail = std::format("{} com tela virtual (portal ScreenCast {}).", desktop,
                                   portal->screenCastVersion);
    }
    return check;
}

SystemCheck touch(const std::optional<PortalSupport>& portal) {
    if (!portal) {
        return {"touch", "Toque", CheckResult::Warning,
                "Só dá para saber quando o serviço de telas responder.", ""};
    }
    if (portal->touch) {
        return {"touch", "Toque", CheckResult::Ok, "O ambiente aceita toque na segunda tela.", ""};
    }
    return {"touch", "Toque", CheckResult::Missing,
            "O ambiente não permite tocar na segunda tela com segurança.",
            "Atualize o ambiente de trabalho. A tela funciona sem o toque."};
}

SystemCheck codec(const char* id, const char* title, const std::optional<VideoCodec>& found) {
    if (!found) {
        return {id, title, CheckResult::Missing, "Nenhum codec H.264 utilizável.",
                "Instale o pacote de codecs H.264 do GStreamer: no Fedora, "
                "gstreamer1-plugin-openh264; no Ubuntu, gstreamer1.0-plugins-bad. Depois, "
                "encerre o MultiDisplay e abra de novo."};
    }
    if (!found->hardware) {
        return {id, title, CheckResult::Warning, std::format("{} usa o processador.", found->label),
                "Instale o driver de vídeo do fabricante para reduzir o consumo e o atraso."};
    }
    return {id, title, CheckResult::Ok, found->label, ""};
}

// Só olha: abrir a webcam daqui mexeria na de uma sessão em andamento.
SystemCheck loopback() {
    if (::access(LoopbackCamera::find(LoopbackCamera::kLabel).c_str(), W_OK) == 0) {
        return {"v4l2", "Câmera em todos os programas", CheckResult::Ok, "Dispositivo V4L2 pronto.",
                ""};
    }
    // Com o módulo já carregado, por exemplo pelo OBS, um novo modprobe não cria nada.
    std::error_code error;
    const bool loaded = std::filesystem::exists("/sys/module/v4l2loopback", error);
    return {"v4l2", "Câmera em todos os programas", CheckResult::Warning,
            "Só programas que usam a câmera do PipeWire verão a webcam. No Chrome, basta ligar a "
            "opção chrome://flags/#enable-webrtc-pipewire-camera.",
            loaded ? "Para os outros também a verem, rode em um terminal: sudo v4l2loopback-ctl "
                     "add --name \"MultiDisplay Camera\" --exclusive-caps 1"
                   : "Para os outros também a verem, instale o v4l2loopback e rode em um terminal: "
                     "sudo modprobe v4l2loopback card_label=\"MultiDisplay Camera\" "
                     "exclusive_caps=1"};
}

SystemCheck network() {
    const auto interfaces = lanInterfaces();
    if (interfaces.empty()) {
        return {"network", "Rede local", CheckResult::Warning,
                "Nenhuma placa de rede com endereço local.",
                "Conecte o computador à rede do aparelho ou use o cabo USB."};
    }
    if (!avahiAvailable()) {
        return {"network", "Rede local", CheckResult::Warning,
                "A descoberta automática está indisponível.",
                "Use o QR Code ou o endereço exibido, ou ative o serviço avahi-daemon."};
    }
    return {"network", "Rede local", CheckResult::Ok, "Pronta para conexão e descoberta.", ""};
}

SystemCheck usb() {
    std::error_code error;
    for (const char* directory : {"/usr/lib/udev/rules.d", "/etc/udev/rules.d"}) {
        if (std::filesystem::exists(std::filesystem::path(directory) / "70-multidisplay.rules",
                                    error)) {
            return {"usb", "Cabo USB", CheckResult::Ok, "Acesso ao aparelho configurado.", ""};
        }
    }
    return {"usb", "Cabo USB", CheckResult::Missing, "Falta a regra de acesso ao aparelho.",
            "Instale o MultiDisplay pelo pacote do sistema, que inclui a regra udev."};
}

} // namespace

std::vector<SystemCheck> diagnoseSystem() {
    const std::optional<PortalSupport> portal = queryPortal(kPortalPatience);
    const std::optional<VideoCodec> encoder = findEncoder();
    std::vector<SystemCheck> checks{graphics(portal), touch(portal),
                                    codec("encoder", "Envio da imagem", encoder),
                                    codec("decoder", "Recepção da câmera", findDecoder(encoder))};
    const bool sound = PipeWireHost::connect() != nullptr;
    checks.push_back({"audio", "Som, microfone e câmera",
                      sound ? CheckResult::Ok : CheckResult::Missing,
                      sound ? "PipeWire em funcionamento." : "O PipeWire não está em execução.",
                      sound ? "" : "Ative os serviços pipewire e wireplumber da sua conta."});
    checks.push_back(loopback());
    checks.push_back(network());
    checks.push_back(usb());
    return checks;
}

bool openDisplaySettings() {
    if (runningOn("KDE")) return launchProgram({"systemsettings", "kcm_kscreen"});
    return launchProgram({"gnome-control-center", "display"});
}

} // namespace md
