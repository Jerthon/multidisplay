// Cofre, rede, sessão, threads e canal de pipes: o que o agente usa do Windows além da mídia.
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <mutex>
#include <shared_mutex>
#include <string>
#include <thread>
#include <vector>

#include <windows.h>
#include <gtest/gtest.h>
#include <wtsapi32.h>

#include "displays.hpp"
#include "md/system/network.hpp"
#include "md/system/session_watch.hpp"
#include "md/system/vault.hpp"
#include "md/transport/socket.hpp"
#include "md/windows/pipe_server.hpp"

namespace md {
namespace {

using namespace std::chrono_literals;

// ---- Cofre ----

TEST(WindowsVault, GuardaDevolveEApagaAIdentidade) {
    // Em um computador de verdade, o teste não pode apagar a identidade de quem usa o MultiDisplay.
    if (vault::load().status != vault::Status::Missing) GTEST_SKIP() << "já existe uma identidade";
    const std::optional<Identity> created = Identity::create();
    ASSERT_TRUE(created);
    ASSERT_TRUE(vault::store(*created));
    const vault::Loaded loaded = vault::load();
    ASSERT_EQ(loaded.status, vault::Status::Ok);
    EXPECT_EQ(loaded.identity->fingerprint(), created->fingerprint());
    EXPECT_TRUE(vault::erase());
    EXPECT_EQ(vault::load().status, vault::Status::Missing);
    EXPECT_TRUE(vault::erase()) << "apagar o que não existe não é uma falha";
}

// ---- Rede ----

TEST(WindowsNetwork, SoOfereceEnderecosLocais) {
    for (const LanInterface& each : lanInterfaces()) {
        EXPECT_FALSE(each.name.empty());
        EXPECT_TRUE(isLocalAddress(each.address));
        EXPECT_FALSE(each.address.starts_with("127."));
    }
}

TEST(WindowsNetwork, NaoAnunciaEmPlacaQueNaoExiste) {
    EXPECT_FALSE(ServiceAnnouncement::publish("{nenhuma}", "MultiDisplay-0000", 47'800, {}));
}

// ---- Sessão ----

TEST(WindowsSession, ContaBloqueioTrocaDeContaESuspensao) {
    std::vector<Presence> seen;
    const SessionWatch watch([&](Presence now) { seen.push_back(now); });
    HWND window = nullptr;
    for (int i = 0; i < 200 && window == nullptr; ++i) {
        std::this_thread::sleep_for(10ms);
        window = ::FindWindowW(L"MultiDisplay.sessao", nullptr);
    }
    ASSERT_NE(window, nullptr);
    // Só volta depois que a janela trata o aviso.
    const auto tell = [window](UINT message, WPARAM event) {
        ::SendMessageW(window, message, event, 0);
    };
    tell(WM_WTSSESSION_CHANGE, WTS_SESSION_LOCK);
    tell(WM_WTSSESSION_CHANGE, WTS_CONSOLE_DISCONNECT);
    tell(WM_WTSSESSION_CHANGE, WTS_CONSOLE_CONNECT);
    tell(WM_WTSSESSION_CHANGE, WTS_SESSION_UNLOCK);
    tell(WM_POWERBROADCAST, PBT_APMSUSPEND);
    tell(WM_POWERBROADCAST, PBT_APMRESUMEAUTOMATIC);
    tell(WM_POWERBROADCAST, PBT_APMRESUMESUSPEND);
    tell(WM_ENDSESSION, FALSE);
    tell(WM_ENDSESSION, TRUE);
    EXPECT_EQ(seen, (std::vector{Presence::Locked, Presence::Away, Presence::Locked, Presence::Here,
                                 Presence::Away, Presence::Here, Presence::Away}));
}

// ---- Telas ----

win::Display displayAt(const wchar_t* device, std::int32_t owner, POINT corner) {
    win::Display display;
    display.device = device;
    display.owner = owner;
    display.corner = corner;
    display.pixels = {1920, 1080};
    return display;
}

TEST(WindowsDisplays, DuplicadaEAQueEstaNoMesmoLugarDeOutra) {
    std::vector found{displayAt(L"A", 0, {0, 0}), displayAt(L"B", 1, {0, 0}),
                      displayAt(L"C", 2, {1920, 0}), displayAt(L"D", 0, {-1920, 0})};
    win::findTwins(found);
    EXPECT_EQ(found[0].twin, L"") << "o monitor da pessoa nunca é a cópia";
    EXPECT_EQ(found[1].twin, L"A");
    EXPECT_EQ(found[2].twin, L"");
    EXPECT_EQ(found[3].twin, L"");
    // Na mesma placa, o Windows dá o mesmo nome às duas.
    found = {displayAt(L"A", 1, {0, 0}), displayAt(L"A", 0, {0, 0})};
    win::findTwins(found);
    EXPECT_EQ(found[0].twin, L"A");
    // Só com aparelhos, cada um repete o outro; junto do monitor da pessoa, é ele que conta.
    found = {displayAt(L"A", 1, {0, 0}), displayAt(L"B", 2, {0, 0})};
    win::findTwins(found);
    EXPECT_EQ(found[0].twin, L"B");
    EXPECT_EQ(found[1].twin, L"A");
    found.push_back(displayAt(L"C", 0, {0, 0}));
    win::findTwins(found);
    EXPECT_EQ(found[0].twin, L"C");
    EXPECT_EQ(found[1].twin, L"C");
}

// ---- Threads ----

// Com a trava da winpthreads, o programa inteiro caía aqui. Ver cmake/windows-mingw.hpp.
TEST(WindowsThreads, DuasEstreiamAMesmaTravaJuntas) {
    std::vector<std::shared_mutex> locks(1'000);
    std::atomic<std::size_t> arrived{0};
    std::size_t entered = 0; // protegido por cada trava, uma de cada vez
    const auto run = [&] {
        for (std::size_t i = 0; i < locks.size(); ++i) {
            ++arrived;
            while (arrived < 2 * (i + 1)) {
            }
            const std::scoped_lock held(locks[i]);
            ++entered;
        }
    };
    {
        const std::jthread other(run);
        run();
    }
    EXPECT_EQ(entered, 2 * locks.size());
}

// ---- Pipes ----

class PipeServerTest : public testing::Test {
  protected:
    static constexpr DWORD kClients = 3;

    // Devolve a cada cliente os bytes que ele manda.
    void echo(HANDLE pipe) {
        ++attended_;
        std::array<char, 16> data{};
        DWORD size = 0;
        while (win::complete(pipe, stop_.get(), INFINITE, size, [&](OVERLAPPED& operation) {
            return ::ReadFile(pipe, data.data(), sizeof data, nullptr, &operation);
        })) {
            const DWORD received = size;
            if (!win::complete(pipe, stop_.get(), 1'000, size, [&](OVERLAPPED& operation) {
                    return ::WriteFile(pipe, data.data(), received, nullptr, &operation);
                })) {
                break;
            }
        }
        --attended_;
    }
    [[nodiscard]] win::Handle connect() const {
        for (int i = 0; i < 200; ++i) {
            win::Handle pipe(::CreateFileW(name_.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr,
                                           OPEN_EXISTING, 0, nullptr));
            if (pipe) return pipe;
            std::this_thread::sleep_for(10ms);
        }
        return {};
    }
    static std::string ask(HANDLE pipe, const std::string& text) {
        std::array<char, 16> data{};
        DWORD size = 0;
        ::WriteFile(pipe, text.data(), static_cast<DWORD>(text.size()), &size, nullptr);
        ::ReadFile(pipe, data.data(), sizeof data, &size, nullptr);
        return {data.data(), size};
    }

    const std::wstring name_ =
        LR"(\\.\pipe\MultiDisplay.teste.)" + std::to_wstring(::GetCurrentProcessId());
    const win::Handle stop_ = win::newEvent();
    std::atomic<int> attended_{0};
    win::PipeServer server_{{name_, L"D:P(A;;GA;;;" + win::currentAccount() + L")",
                             PIPE_ACCESS_DUPLEX, PIPE_TYPE_BYTE, kClients, 64},
                            stop_.get(),
                            [this](HANDLE pipe) { echo(pipe); }};
};

TEST_F(PipeServerTest, AtendeVariosERecebeOutroQuandoUmSai) {
    ASSERT_TRUE(server_.open());
    std::thread thread([this] { server_.run(INFINITE); });
    std::vector<win::Handle> clients;
    for (DWORD i = 0; i < kClients; ++i) {
        clients.push_back(connect());
        ASSERT_TRUE(clients.back());
        EXPECT_EQ(ask(clients.back().get(), "a" + std::to_string(i)), "a" + std::to_string(i));
    }
    EXPECT_EQ(attended_, static_cast<int>(kClients));
    clients.erase(clients.begin());
    const win::Handle late = connect();
    ASSERT_TRUE(late);
    EXPECT_EQ(ask(late.get(), "b"), "b");
    // Quem ainda está conectado não impede o fim.
    ::SetEvent(stop_.get());
    thread.join();
}

TEST_F(PipeServerTest, TerminaDepoisDeUmTempoSemNinguem) {
    ASSERT_TRUE(server_.open());
    std::thread thread([this] { server_.run(200); });
    {
        const win::Handle client = connect();
        ASSERT_TRUE(client);
        std::this_thread::sleep_for(400ms);
        EXPECT_EQ(ask(client.get(), "c"), "c") << "com alguém conectado, o prazo não conta";
    }
    thread.join();
}

} // namespace
} // namespace md
