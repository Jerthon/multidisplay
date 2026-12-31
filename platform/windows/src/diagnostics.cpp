// Verificações que a pessoa pode repetir. Cada falha diz o que fazer, e não só o que faltou.
#include "md/system/diagnostics.hpp"

#include <format>
#include <optional>

#include <windows.h>
#include <shellapi.h>

#include "endpoints.hpp"
#include "h264_encoder.hpp"
#include "md/system/network.hpp"
#include "md/windows/win32.hpp"
#include "monitor.hpp"
#include "screen_touch.hpp"
#include "virtual_camera.hpp"

namespace md {
namespace {

using namespace win;

constexpr const char* kReinstall = "Instale o MultiDisplay de novo pelo instalador.";

SystemCheck screen() {
    if (monitorServiceInstalled()) {
        return {"screen", "Segunda tela", CheckResult::Ok,
                "O serviço que cria a tela do aparelho está instalado.", ""};
    }
    return {"screen", "Segunda tela", CheckResult::Missing,
            "Falta o serviço que cria a tela do aparelho.", kReinstall};
}

SystemCheck touch() {
    if (ScreenTouch::open()) {
        return {"touch", "Toque", CheckResult::Ok, "O Windows aceita toque na segunda tela.", ""};
    }
    return {"touch", "Toque", CheckResult::Missing,
            "Este Windows não aceita toque vindo de um programa.",
            "Atualize o Windows. A tela funciona sem o toque."};
}

SystemCheck codec(const char* id, const char* title, const std::optional<VideoCodec>& found,
                  bool expectHardware) {
    if (!found) {
        return {id, title, CheckResult::Missing, "Nenhum codec H.264 utilizável.",
                "Nas edições N do Windows, instale o Media Feature Pack em Configurações > "
                "Sistema > Recursos opcionais e reinicie o computador."};
    }
    if (expectHardware && !found->hardware) {
        return {id, title, CheckResult::Warning, std::format("{} usa o processador.", found->label),
                "Instale o driver de vídeo do fabricante para reduzir o consumo e o atraso."};
    }
    return {id, title, CheckResult::Ok, found->label, ""};
}

SystemCheck sound() {
    if (endpoint({})) {
        return {"audio", "Som no aparelho", CheckResult::Ok,
                "O aparelho repete o som que toca neste computador.", ""};
    }
    return {"audio", "Som no aparelho", CheckResult::Warning,
            "Este computador não tem nenhuma saída de som.",
            "Ligue uma caixa de som, um fone ou um monitor com som. O aparelho repete o que toca "
            "nela."};
}

SystemCheck microphone() {
    if (const auto cable = virtualCable(1)) {
        return {"microphone", "Microfone", CheckResult::Ok,
                std::format("A voz do aparelho chega aos programas pelo microfone \"{}\".",
                            narrow(cable->recorder)),
                ""};
    }
    return {"microphone", "Microfone", CheckResult::Warning,
            "O Windows só aceita um microfone novo por um cabo de áudio virtual, e não há nenhum.",
            "Instale um cabo de áudio virtual, como o VB-CABLE, reinicie o computador e conecte o "
            "aparelho de novo."};
}

SystemCheck camera() {
    if (VirtualCamera::supported()) {
        return {"camera", "Câmera", CheckResult::Ok,
                "O aparelho pode ser a webcam dos programas deste computador.", ""};
    }
    OSVERSIONINFOEXW wanted{};
    wanted.dwOSVersionInfoSize = sizeof wanted;
    wanted.dwBuildNumber = 22'000; // o primeiro Windows 11
    const bool recent =
        ::VerifyVersionInfoW(&wanted, VER_BUILDNUMBER,
                             ::VerSetConditionMask(0, VER_BUILDNUMBER, VER_GREATER_EQUAL)) != 0;
    if (!recent) {
        return {"camera", "Câmera", CheckResult::Missing,
                "Só o Windows 11 aceita uma webcam vinda de um programa.",
                "Atualize para o Windows 11 se quiser usar a câmera do aparelho."};
    }
    return {"camera", "Câmera", CheckResult::Missing,
            "A câmera do MultiDisplay não está instalada.", kReinstall};
}

SystemCheck network() {
    const auto interfaces = lanInterfaces();
    if (interfaces.empty()) {
        return {"network", "Rede local", CheckResult::Warning,
                "Nenhuma placa de rede com endereço local.",
                "Conecte o computador à rede do aparelho."};
    }
    return {"network", "Rede local", CheckResult::Ok, "Pronta para conexão e descoberta.", ""};
}

SystemCheck cable() {
    for (const LanInterface& each : lanInterfaces()) {
        if (!each.phone) continue;
        return {"usb", "Cabo USB", CheckResult::Ok,
                "O aparelho está ligado pelo cabo e divide a conexão dele.", ""};
    }
    return {"usb", "Cabo USB", CheckResult::Ok,
            "Para usar o cabo, ligue no aparelho a opção de dividir a internet por USB e escolha "
            "essa conexão nas preferências.",
            ""};
}

} // namespace

std::vector<SystemCheck> diagnoseSystem() {
    return {screen(),
            touch(),
            codec("encoder", "Envio da imagem", findEncoder(), true),
            codec("decoder", "Recepção da câmera", decoder(), false),
            sound(),
            microphone(),
            camera(),
            network(),
            cable()};
}

bool openDisplaySettings() {
    const auto result = reinterpret_cast<INT_PTR>(
        ::ShellExecuteW(nullptr, L"open", L"ms-settings:display", nullptr, nullptr, SW_SHOWNORMAL));
    return result > 32; // abaixo disso, a resposta é um código de erro
}

} // namespace md
