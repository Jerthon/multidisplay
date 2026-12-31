// Pedidos ao portal da área de trabalho. O que está em jogo é a privacidade: nunca transmitir um
// monitor de verdade, nunca pedir o teclado e só lembrar a autorização se a pessoa quiser.
#include <cstdlib>
#include <filesystem>
#include <future>
#include <memory>
#include <optional>
#include <string>
#include <thread>

#include <gtest/gtest.h>
#include <sys/socket.h>
#include <sys/un.h>

#include "fake_portal.hpp"

using namespace md;
using namespace md::test;

namespace {

constexpr std::uint32_t kKeyboard = 1;
constexpr std::uint32_t kPointer = 2;
constexpr std::uint32_t kTouch = 4;
constexpr std::uint32_t kMonitor = 1;
constexpr std::uint32_t kVirtual = 4;
constexpr Micros kPatience{5'000'000};
// Folga para uma máquina carregada, e ainda longe dos prazos do portal.
constexpr Millis kSoon{1'500};

class PortalTest : public testing::Test {
  protected:
    static void SetUpTestSuite() {
        std::string folder = std::filesystem::temp_directory_path() / "multidisplay-XXXXXX";
        ASSERT_NE(mkdtemp(folder.data()), nullptr);
        folder_ = folder;
        bus_ = std::make_unique<PrivateBus>(folder);
    }
    static void TearDownTestSuite() {
        bus_.reset();
        std::filesystem::remove_all(folder_);
    }
    PortalTest() { unsetenv("XDG_CURRENT_DESKTOP"); }

    void open(ScreenRequest request) {
        session = std::make_unique<PortalSession>(
            std::move(request),
            PortalSession::Events{
                .granted = [this](ScreenGrant g) { seen.change([&] { grant = std::move(g); }); },
                .failed = [this](Reason r) { seen.change([&] { failure = r; }); },
                .revoked = [this] { seen.change([&] { revoked = true; }); }});
    }
    [[nodiscard]] bool granted() {
        return seen.wait([this] { return grant.has_value(); });
    }
    [[nodiscard]] bool failedWith(Reason reason) {
        return seen.wait([&] { return failure == reason; });
    }

    Observed seen;
    std::optional<ScreenGrant> grant;
    std::optional<Reason> failure;
    bool revoked = false;
    std::unique_ptr<PortalSession> session; // por último: a thread dele usa os anteriores

    static inline std::filesystem::path folder_;

  private:
    static inline std::unique_ptr<PrivateBus> bus_;
};

} // namespace

TEST_F(PortalTest, SemPortalNaoHaTela) {
    open({true, false, {}});
    EXPECT_TRUE(failedWith(Reason::Unsupported));
    const auto support = queryPortal(kPatience);
    ASSERT_TRUE(support); // não existir também é uma resposta
    EXPECT_FALSE(support->virtualScreen);
}

// No limite de conexões ou saindo, o barramento aceita a nova e a desfaz em seguida.
TEST_F(PortalTest, BarramentoQueDesligaNaoDerrubaOAgente) {
    const char* current = std::getenv("DBUS_SESSION_BUS_ADDRESS");
    ASSERT_NE(current, nullptr);
    const std::string usual = current;
    const std::string path = folder_ / "cheio";
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    ASSERT_LT(path.copy(address.sun_path, sizeof(address.sun_path)), sizeof(address.sun_path));
    const UniqueFd listener(socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0));
    ASSERT_EQ(bind(listener.get(), reinterpret_cast<const sockaddr*>(&address), sizeof(address)),
              0);
    ASSERT_EQ(listen(listener.get(), 4), 0);
    const std::jthread refusing([&] {
        while (true) {
            const UniqueFd guest(accept(listener.get(), nullptr, nullptr));
            if (!guest.valid()) return;
            // Fechar sem ouvir seria outro caso: o cliente nem se consideraria ligado.
            char first = 0;
            (void)!read(guest.get(), &first, 1);
        }
    });
    setenv("DBUS_SESSION_BUS_ADDRESS", ("unix:path=" + path).c_str(), 1);
    open({true, false, {}});
    EXPECT_TRUE(failedWith(Reason::Internal));
    session.reset();
    setenv("DBUS_SESSION_BUS_ADDRESS", usual.c_str(), 1);
    shutdown(listener.get(), SHUT_RDWR); // solta o accept()
}

TEST_F(PortalTest, PedeSoTelaVirtualEToque) {
    FakePortal portal;
    portal.answers = {{}};
    const auto support = queryPortal(kPatience);
    ASSERT_TRUE(support);
    EXPECT_TRUE(support->virtualScreen);
    EXPECT_TRUE(support->touch);
    open({true, false, {}});
    ASSERT_TRUE(granted());
    EXPECT_TRUE(grant->eis.valid());
    EXPECT_EQ(grant->mappingId, "saida-virtual");
    portal.change([&] {
        ASSERT_NE(portal.find("SelectDevices"), nullptr);
        ASSERT_NE(portal.find("SelectSources"), nullptr);
        EXPECT_EQ(portal.find("SelectDevices")->numbers.at("types"), kTouch);
        EXPECT_EQ(portal.find("SelectSources")->numbers.at("types"), kVirtual);
        EXPECT_EQ(portal.find("SelectSources")->numbers.at("multiple"), 0U);
        // Sem a pessoa pedir, nem a opção de lembrar é oferecida.
        for (const FakePortal::Call& call : portal.calls) {
            EXPECT_FALSE(call.numbers.contains("persist_mode")) << call.member;
        }
    });
}

// Sem se apresentar, o que o sistema lembrou de quem abriu pelo menu não valeria para o serviço.
TEST_F(PortalTest, ApresentaSeAntesDePedirATela) {
    FakePortal portal;
    portal.answers = {{}};
    open({true, false, {}});
    ASSERT_TRUE(granted());
    EXPECT_EQ(portal.read([&] { return portal.program; }), "br.multidisplay.Host");
}

TEST_F(PortalTest, PortalQueNaoConheceAApresentacaoTambemServe) {
    FakePortal portal;
    portal.registry = false;
    portal.answers = {{}};
    open({true, false, {}});
    EXPECT_TRUE(granted());
}

TEST_F(PortalTest, NoGnomePedeOPonteiroMasNuncaOTeclado) {
    setenv("XDG_CURRENT_DESKTOP", "ubuntu:GNOME", 1);
    FakePortal portal;
    portal.answers = {{}};
    open({true, false, {}});
    ASSERT_TRUE(granted());
    portal.change([&] {
        const std::uint32_t types = portal.find("SelectDevices")->numbers.at("types");
        EXPECT_EQ(types, kTouch | kPointer);
        EXPECT_EQ(types & kKeyboard, 0U);
    });
}

TEST_F(PortalTest, MonitorDeVerdadeERecusado) {
    FakePortal portal;
    portal.answers = {{.source = kMonitor}};
    open({false, false, {}});
    EXPECT_TRUE(failedWith(Reason::Unsupported));
    EXPECT_FALSE(grant);
    EXPECT_TRUE(portal.wait([&] { return portal.closed.size() == 1; }));
}

TEST_F(PortalTest, RecusaDaPessoaEncerraASessao) {
    FakePortal portal;
    portal.answers = {{.code = 1}};
    open({true, false, {}});
    EXPECT_TRUE(failedWith(Reason::PermissionDenied));
    EXPECT_TRUE(portal.wait([&] { return portal.closed.size() == 1; }));
}

TEST_F(PortalTest, SemInteracaoNaoHaCanalDeToque) {
    FakePortal portal;
    portal.answers = {{.devices = 0}};
    open({true, false, {}});
    ASSERT_TRUE(granted());
    EXPECT_FALSE(grant->eis.valid());
}

TEST_F(PortalTest, LembraATelaComToque) {
    FakePortal portal;
    portal.answers = {{.token = "primeiro"}, {.token = "segundo"}};
    open({true, true, {}});
    ASSERT_TRUE(granted());
    EXPECT_EQ(grant->token, "primeiro");
    session.reset();
    grant.reset();
    open({true, true, "primeiro"});
    ASSERT_TRUE(granted());
    EXPECT_EQ(grant->token, "segundo");
    portal.change([&] {
        const auto* first = portal.find("SelectDevices");
        const auto* second = portal.find("SelectDevices", 1);
        ASSERT_NE(second, nullptr);
        EXPECT_EQ(first->numbers.at("persist_mode"), 2U);
        EXPECT_FALSE(first->texts.contains("restore_token"));
        EXPECT_EQ(second->texts.at("restore_token"), "primeiro");
        // Em sessões com toque, o portal rejeita estas opções na escolha da tela.
        EXPECT_FALSE(portal.find("SelectSources")->numbers.contains("persist_mode"));
        EXPECT_FALSE(portal.find("SelectSources", 1)->texts.contains("restore_token"));
    });
}

TEST_F(PortalTest, LembraATelaSozinha) {
    FakePortal portal;
    portal.answers = {{.token = "novo"}};
    open({false, true, "antigo"});
    ASSERT_TRUE(granted());
    EXPECT_EQ(grant->token, "novo");
    portal.change([&] {
        EXPECT_EQ(portal.find("SelectDevices"), nullptr);
        EXPECT_EQ(portal.find("SelectSources")->numbers.at("persist_mode"), 2U);
        EXPECT_EQ(portal.find("SelectSources")->texts.at("restore_token"), "antigo");
    });
}

TEST_F(PortalTest, AutorizacaoLembradaQueNaoServeVoltaAPerguntar) {
    FakePortal portal;
    portal.answers = {{.source = kMonitor}, {}};
    open({true, true, "antigo"});
    ASSERT_TRUE(granted());
    EXPECT_FALSE(failure);
    portal.change([&] {
        EXPECT_EQ(portal.closed.size(), 1U);
        EXPECT_EQ(portal.find("SelectDevices")->texts.at("restore_token"), "antigo");
        EXPECT_FALSE(portal.find("SelectDevices", 1)->texts.contains("restore_token"));
    });
}

TEST_F(PortalTest, ParadaPeloSistemaEAvisada) {
    FakePortal portal;
    portal.answers = {{}};
    open({true, false, {}});
    ASSERT_TRUE(granted());
    portal.revoke();
    EXPECT_TRUE(seen.wait([&] { return revoked; }));
}

TEST_F(PortalTest, DesistirFechaAJanelaDoSistema) {
    FakePortal portal;
    open({true, false, {}});
    ASSERT_TRUE(portal.wait([&] { return portal.find("Start") != nullptr; }));
    session.reset();
    EXPECT_FALSE(grant);
    EXPECT_FALSE(failure);
    EXPECT_TRUE(portal.wait([&] { return portal.closed.size() == 1; }));
}

// O portal do Ubuntu 26.04 para de responder por mais de um minuto quando o PipeWire reinicia.
TEST_F(PortalTest, PortalTravadoNaoPrendeQuemPergunta) {
    FakePortal portal;
    portal.freeze(true);
    auto answer = std::async(std::launch::async, [] { return queryPortal(Micros{100'000}); });
    ASSERT_EQ(answer.wait_for(kSoon), std::future_status::ready);
    EXPECT_FALSE(answer.get());
    portal.freeze(false);
    EXPECT_TRUE(queryPortal(kPatience));
}

TEST_F(PortalTest, ATelaAbreQuandoOPortalDestrava) {
    FakePortal portal;
    portal.answers = {{}};
    portal.freeze(true);
    open({true, false, {}});
    std::this_thread::sleep_for(Millis{200});
    EXPECT_FALSE(failure);
    portal.freeze(false);
    EXPECT_TRUE(granted());
}

TEST_F(PortalTest, DesistirNaoEsperaOPortalTravado) {
    FakePortal portal;
    portal.freeze(true);
    open({true, false, {}});
    std::this_thread::sleep_for(Millis{50});
    auto closing = std::async(std::launch::async, [this] { session.reset(); });
    EXPECT_EQ(closing.wait_for(kSoon), std::future_status::ready);
    portal.freeze(false);
}

TEST_F(PortalTest, PortalQueCaiNaoDeixaAPessoaEsperando) {
    auto portal = std::make_unique<FakePortal>();
    open({true, false, {}});
    ASSERT_TRUE(portal->wait([&] { return portal->find("Start") != nullptr; }));
    portal.reset();
    EXPECT_TRUE(failedWith(Reason::Internal));
}

TEST_F(PortalTest, PortalQueReiniciouNaoDeixaATelaParaTras) {
    FakeBackend backend;
    auto portal = std::make_unique<FakePortal>();
    portal->answers = {{}};
    open({true, false, {}});
    ASSERT_TRUE(granted());
    portal.reset();
    const FakePortal restarted;
    session.reset();
    EXPECT_TRUE(backend.wait([&] { return backend.closed.size() == 1; }));
}

TEST_F(PortalTest, ComOPortalNormalSoEleFechaASessao) {
    FakeBackend backend;
    FakePortal portal;
    portal.answers = {{}};
    open({true, false, {}});
    ASSERT_TRUE(granted());
    session.reset();
    EXPECT_TRUE(portal.wait([&] { return portal.closed.size() == 1; }));
    backend.change([&] { EXPECT_TRUE(backend.closed.empty()); });
}
