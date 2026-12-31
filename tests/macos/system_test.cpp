// Cofre, rede, sessão, diagnóstico e programas: o que o agente usa do macOS além da tela e do som.
#include <array>
#include <atomic>
#include <chrono>
#include <string>
#include <thread>
#include <vector>

#include <fcntl.h>
#include <gmock/gmock.h>
#include <gtest/gtest.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

#include "md/macos/virtual_display.hpp"
#include "md/system/computer.hpp"
#include "md/system/diagnostics.hpp"
#include "md/system/network.hpp"
#include "md/system/session_watch.hpp"
#include "md/system/vault.hpp"
#include "md/transport/socket.hpp"
#include "process.hpp"

namespace md {
namespace {

using namespace std::chrono_literals;

// ---- Cofre ----

TEST(MacosVault, GuardaDevolveEApagaAIdentidade) {
    const vault::Status before = vault::load().status;
    // Em um Mac de verdade, o teste não pode apagar a identidade de quem usa o MultiDisplay.
    if (before == vault::Status::Ok) GTEST_SKIP() << "já existe uma identidade";
    ASSERT_EQ(before, vault::Status::Missing);
    const std::optional<Identity> created = Identity::create();
    ASSERT_TRUE(created);
    ASSERT_TRUE(vault::store(*created));
    const vault::Loaded loaded = vault::load();
    EXPECT_TRUE(vault::erase());
    ASSERT_EQ(loaded.status, vault::Status::Ok);
    EXPECT_EQ(loaded.identity->fingerprint(), created->fingerprint());
    EXPECT_EQ(vault::load().status, vault::Status::Missing);
    EXPECT_TRUE(vault::erase()) << "apagar o que não existe não é uma falha";
}

// ---- Rede ----

TEST(MacosNetwork, SoOfereceEnderecosLocaisENelesAnuncia) {
    for (const LanInterface& each : lanInterfaces()) {
        EXPECT_FALSE(each.name.empty());
        EXPECT_TRUE(isLocalAddress(each.address)) << each.address;
        EXPECT_FALSE(each.address.starts_with("127."));
        EXPECT_TRUE(ServiceAnnouncement::publish(each.name, "MultiDisplay-0000", 47'800, {}));
    }
}

TEST(MacosNetwork, NaoAnunciaEmPlacaQueNaoExiste) {
    EXPECT_FALSE(ServiceAnnouncement::publish("nenhuma0", "MultiDisplay-0000", 47'800, {}));
}

// ---- Sessão ----

TEST(MacosSessionWatch, EnquantoNadaMudaNaoAvisa) {
    std::atomic<int> notices{0};
    {
        const SessionWatch watch([&](Presence) { ++notices; });
        std::this_thread::sleep_for(1'200ms); // duas perguntas ao macOS
    }
    EXPECT_EQ(notices, 0);
}

// ---- Computador ----

// Se isto falhar, a Apple mudou a API das telas virtuais, que não é documentada.
TEST(MacosComputer, SabeCriarTelasVirtuais) {
    EXPECT_TRUE(VirtualDisplay::supported());
}

TEST(MacosComputer, SoOfereceOQueConsegueCumprir) {
    EXPECT_EQ(Computer::system(), "macos");
    Computer computer;
    const std::shared_ptr<HostPlatform> platform = computer.platform(1);
    const HostAbilities abilities = platform->abilities();
    const auto offers = [&](Feature feature) { return abilities.available[index(feature)]; };
    EXPECT_TRUE(offers(Feature::Screen));
    EXPECT_TRUE(offers(Feature::Touch));
    EXPECT_FALSE(abilities.encoder.empty());
    EXPECT_FALSE(abilities.screen.empty());
    EXPECT_TRUE(abilities.placement);
    // Sem nome, a janela explica que o aparelho repete o som do computador. O agente ainda precisa saber
    // onde tocar o teste.
    EXPECT_TRUE(offers(Feature::Playback));
    EXPECT_TRUE(abilities.speakers.label.empty());
    EXPECT_FALSE(abilities.speakers.node.empty());
    EXPECT_EQ(offers(Feature::Microphone), !abilities.microphone.label.empty());
    EXPECT_FALSE(offers(Feature::Camera));
    EXPECT_TRUE(abilities.camera.label.empty());
    EXPECT_TRUE(platform->intact());
}

TEST(MacosDiagnostics, DizOQueFazerQuandoFaltaAlgo) {
    std::vector<std::string> ids;
    for (const SystemCheck& each : diagnoseSystem()) {
        ids.push_back(each.id);
        EXPECT_FALSE(each.title.empty()) << each.id;
        EXPECT_FALSE(each.detail.empty()) << each.id;
        EXPECT_TRUE(each.result != CheckResult::Missing || !each.fix.empty()) << each.id;
    }
    EXPECT_THAT(ids,
                testing::ElementsAre("screen", "touch", "encoder", "microphone", "network", "usb"));
}

// ---- Programas ----

TEST(MacosProcess, ConversaPeloCanal) {
    std::array<int, 2> ends{};
    ASSERT_EQ(::socketpair(AF_UNIX, SOCK_STREAM, 0, ends.data()), 0);
    const pid_t child = startProgram({"/bin/cat"}, ends[1]);
    ::close(ends[1]);
    ASSERT_GT(child, 0);
    EXPECT_EQ(::write(ends[0], "oi", 2), 2);
    ::shutdown(ends[0], SHUT_WR); // o fim da entrada, que faz o programa sair
    std::array<char, 8> answer{};
    EXPECT_EQ(::read(ends[0], answer.data(), answer.size()), 2);
    EXPECT_STREQ(answer.data(), "oi");
    ::close(ends[0]);
    EXPECT_TRUE(endProgram(child, 10s));
}

TEST(MacosProcess, EncerraOQuePassaDoPrazo) {
    const pid_t child = startProgram({"/bin/sleep", "60"});
    ASSERT_GT(child, 0);
    EXPECT_FALSE(endProgram(child, 100ms));
    EXPECT_EQ(::waitpid(child, nullptr, WNOHANG), -1) << "o programa não foi recolhido";
}

TEST(MacosProcess, PercebeAFalha) {
    const pid_t child = startProgram({"/usr/bin/false"});
    ASSERT_GT(child, 0);
    EXPECT_FALSE(endProgram(child, 10s));
    EXPECT_LT(startProgram({"/nenhum/programa"}), 0);
}

// Quem recebesse as conexões dos aparelhos ou o cofre poderia usá-los.
TEST(MacosProcess, NaoPassaAdianteOQueEstaAberto) {
    const int open = ::open("/dev/null", O_RDONLY); // sem O_CLOEXEC, de propósito
    ASSERT_GT(open, STDERR_FILENO);
    const auto sees = [](int descriptor) {
        const pid_t child =
            startProgram({"/bin/test", "-e", "/dev/fd/" + std::to_string(descriptor)});
        return child > 0 && endProgram(child, 10s);
    };
    EXPECT_TRUE(sees(STDIN_FILENO));
    EXPECT_FALSE(sees(open));
    ::close(open);
}

} // namespace
} // namespace md
