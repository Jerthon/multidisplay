// Ensaio da integração com o sistema: cofre real, logind e Avahi simulados, diagnóstico e tom.
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "md/core/clock.hpp"
#include "md/host/settings.hpp"
#include "md/linux/network.hpp"
#include "md/linux/pipewire_nodes.hpp"
#include "md/linux/vault.hpp"
#include "md/system/diagnostics.hpp"
#include "md/system/session_watch.hpp"
#include "md/system/test_tone.hpp"
#include "probe.hpp"

using namespace md;
using namespace md::test;

namespace {

bool logged(std::string_view text) {
    const std::vector<char> log = readFile("/tmp/system.log");
    return std::string_view(log.data(), log.size()).find(text) != std::string_view::npos;
}
void command(const char* text) {
    std::ofstream("/tmp/system.fifo") << text << std::endl;
}

} // namespace

int main() {
    // Cofre.
    const vault::Loaded empty = vault::load();
    check(empty.status == vault::Status::Missing, "cofre acessível e ainda vazio");
    const Identity created = *Identity::create();
    check(vault::store(created), "identidade guardada no cofre");
    const vault::Loaded loaded = vault::load();
    check(loaded.identity && loaded.identity->fingerprint() == created.fingerprint(),
          "a mesma identidade volta do cofre");
    vault::keepScreenToken(1, true, "com toque");
    vault::keepScreenToken(1, false, "sem toque");
    vault::keepScreenToken(2, true, "do segundo");
    check(vault::screenToken(1, true) == "com toque" &&
              vault::screenToken(1, false) == "sem toque" &&
              vault::screenToken(2, true) == "do segundo",
          "cada aparelho e cada tipo de autorização da tela têm o seu lugar");
    vault::keepScreenToken(1, false, "");
    check(vault::screenToken(1, false).empty() && !vault::screenToken(1, true).empty(),
          "autorização que não veio de novo é esquecida");
    vault::forgetScreenTokens(1);
    check(vault::screenToken(1, true).empty() && !vault::screenToken(2, true).empty(),
          "esquecer um aparelho preserva a do outro");
    vault::forgetScreenTokens();
    check(vault::screenToken(2, true).empty() && vault::load().identity,
          "esquecer todas preserva a identidade");
    vault::keepScreenToken(kMaxDevices, true, "resto");
    check(vault::erase() && vault::load().status == vault::Status::Missing &&
              vault::screenToken(kMaxDevices, true).empty(),
          "a desinstalação não deixa nada no cofre");

    // Bloqueio, troca de usuário e suspensão.
    std::atomic<Presence> presence{Presence::Here};
    std::atomic<int> changes{0};
    {
        SessionWatch watch([&](Presence now) {
            presence = now;
            ++changes;
        });
        const auto becomes = [&](Presence expected) {
            return eventually([&] { return presence == expected; });
        };
        check(eventually([] { return logged("adiamento sleep delay"); }), "suspensão adiável");
        command("bloquear");
        check(becomes(Presence::Locked), "bloqueio de tela percebido");
        command("desbloquear");
        check(becomes(Presence::Here), "desbloqueio percebido");
        command("trocar");
        check(becomes(Presence::Away), "troca de usuário percebida");
        command("voltar");
        check(becomes(Presence::Here), "volta à sessão percebida");
        // O computador se bloqueia ao dormir, e acorda bloqueado.
        command("bloquear");
        check(becomes(Presence::Locked), "bloqueio antes da suspensão percebido");
        command("suspender");
        check(becomes(Presence::Away) && eventually([] { return logged("liberado"); }),
              "suspensão liberada só depois do aviso");
        command("acordar");
        check(becomes(Presence::Locked), "o computador que acorda bloqueado continua bloqueado");
        command("desbloquear");
        check(becomes(Presence::Here), "retorno da suspensão");
        check(changes == 8, "nenhum aviso repetido");
    }

    // Rede. O contêiner só tem placas virtuais, que não podem ser oferecidas.
    for (const LanInterface& item : lanInterfaces()) std::printf("        %s\n", item.name.c_str());
    check(std::ranges::all_of(lanInterfaces(), [](const auto& i) { return i.name == "lo"; }),
          "placas virtuais ficam de fora");
    check(avahiAvailable(), "Avahi disponível");
    const auto service =
        ServiceAnnouncement::publish("lo", "MultiDisplay-AB12", 47800, {{"v", "1"}});
    check(service && logged("anúncio 1 0 MultiDisplay-AB12 _multidisplay._tcp 47800 v=1") &&
              logged("publicado"),
          "anúncio restrito à placa escolhida");

    // Diagnóstico.
    for (const SystemCheck& item : diagnoseSystem()) {
        std::printf("        %d %s: %s %s\n", static_cast<int>(item.result), item.title.c_str(),
                    item.detail.c_str(), item.fix.c_str());
        if (item.id == "screen" || item.id == "touch" || item.id == "audio") {
            check(item.result == CheckResult::Ok, "função disponível");
        }
    }
    run("pkill -STOP -f '/xdg-desktop-portal$'");
    const std::vector<SystemCheck> frozen = diagnoseSystem();
    run("pkill -CONT -f '/xdg-desktop-portal$'");
    check(std::ranges::any_of(frozen,
                              [](const SystemCheck& item) {
                                  return item.id == "screen" &&
                                         item.detail.ends_with("não está respondendo.");
                              }),
          "o diagnóstico aponta o portal travado, e não falta de suporte");

    // Tom de teste pela saída virtual.
    const auto host = PipeWireHost::connect();
    std::mutex mutex;
    float peak = 0.0F;
    const DeviceName name{"MultiDisplay Speakers", "multidisplay.speakers"};
    const auto speakers = VirtualSpeakers::create(host, name, [&](auto samples) {
        const std::lock_guard lock(mutex);
        for (const float v : samples) peak = std::max(peak, std::abs(v));
    });
    std::this_thread::sleep_for(Millis{500});
    const auto tone = TestTone::play(name.node);
    check(eventually([&] {
              const std::lock_guard lock(mutex);
              return peak > 0.2F;
          }),
          "o teste de som sai pelo MultiDisplay Speakers");
    return failures == 0 ? 0 : 1;
}
