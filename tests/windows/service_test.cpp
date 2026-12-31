// O serviço que cria as telas, conversando com ele como o agente conversa. As telas são de mentira: o que
// se confere é a quem ele atende e o que recusa.
#include <format>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <gtest/gtest.h>

#include "md/windows/monitor_pipe.hpp"
#include "md/windows/win32.hpp"
#include "server.hpp"

namespace md::win {
namespace {

class ServiceTest : public testing::Test {
  protected:
    void SetUp() override {
        thread_ = std::thread([this] { server_.run(); });
        client_ = connect();
        if (!client_) GTEST_SKIP() << "só o próprio Windows pode ser o dono do pipe do serviço";
    }
    void TearDown() override {
        client_.reset();
        ::SetEvent(stop_.get());
        thread_.join();
    }

    static Handle connect() {
        for (int i = 0; i < 100; ++i) {
            Handle pipe(
                ::CreateFileW(kMonitorPipe, kMonitorAccess, 0, nullptr, OPEN_EXISTING, 0, nullptr));
            if (pipe) {
                DWORD mode = PIPE_READMODE_MESSAGE;
                ::SetNamedPipeHandleState(pipe.get(), &mode, nullptr, nullptr);
                return pipe;
            }
            ::Sleep(10);
        }
        return {};
    }
    static MonitorStatus ask(HANDLE pipe, MonitorRequest request) {
        MonitorReply reply{0, MonitorStatus::Ok};
        DWORD size = 0;
        EXPECT_NE(::TransactNamedPipe(pipe, &request, sizeof request, &reply, sizeof reply, &size,
                                      nullptr),
                  0);
        EXPECT_EQ(reply.version, kMonitorVersion);
        return reply.status;
    }

    // O que as telas de mentira ouviram, na ordem.
    std::vector<std::string> asked() {
        const std::lock_guard lock(mutex_);
        return asked_;
    }
    void note(std::string text) {
        const std::lock_guard lock(mutex_);
        asked_.push_back(std::move(text));
    }

    std::mutex mutex_;
    std::vector<std::string> asked_;
    const Handle stop_ = newEvent();
    Server server_{{[this](std::uint32_t number, Size size) {
                        note(std::format("cria {} {}x{}", number, size.width, size.height));
                        return MonitorStatus::Ok;
                    },
                    [this](std::uint32_t number) { note("tira " + std::to_string(number)); }},
                   stop_.get()};
    std::thread thread_;
    Handle client_;
};

TEST_F(ServiceTest, RecusaPedidosForaDoCombinado) {
    const MonitorRequest good{kMonitorVersion, 1, 1280, 800};
    const auto with = [&](auto change) {
        MonitorRequest request = good;
        change(request);
        return ask(client_.get(), request);
    };
    EXPECT_EQ(with([](auto& r) { r.version = 2; }), MonitorStatus::Invalid);
    EXPECT_EQ(with([](auto& r) { r.number = 0; }), MonitorStatus::Invalid);
    EXPECT_EQ(with([](auto& r) { r.number = kLastMonitor + 1; }), MonitorStatus::Invalid);
    EXPECT_EQ(with([](auto& r) { r.width = kShortestSide - 2; }), MonitorStatus::Invalid);
    EXPECT_EQ(with([](auto& r) { r.height = kLongestSide + 2; }), MonitorStatus::Invalid);
    EXPECT_EQ(with([](auto& r) { r.width = 1281; }), MonitorStatus::Invalid);
    EXPECT_TRUE(asked().empty());
}

TEST_F(ServiceTest, UmaTelaPorConexaoEUmaConexaoPorAparelho) {
    EXPECT_EQ(ask(client_.get(), {kMonitorVersion, 1, 1280, 800}), MonitorStatus::Ok);
    EXPECT_EQ(ask(client_.get(), {kMonitorVersion, 1, 800, 1280}), MonitorStatus::Ok);
    EXPECT_EQ(ask(client_.get(), {kMonitorVersion, 2, 1280, 800}), MonitorStatus::Invalid);
    {
        const Handle other = connect();
        ASSERT_TRUE(other);
        EXPECT_EQ(ask(other.get(), {kMonitorVersion, 1, 1280, 800}), MonitorStatus::Taken);
    }
    EXPECT_EQ(asked(), (std::vector<std::string>{"cria 1 1280x800", "cria 1 800x1280"}));
    // Com o fim da conexão a tela some, e o número volta a estar livre.
    client_.reset();
    MonitorStatus status = MonitorStatus::Taken;
    for (int i = 0; i < 100 && status == MonitorStatus::Taken; ++i) {
        const Handle next = connect();
        ASSERT_TRUE(next);
        status = ask(next.get(), {kMonitorVersion, 1, 1920, 1080});
        ::Sleep(10);
    }
    EXPECT_EQ(status, MonitorStatus::Ok);
    ASSERT_GE(asked().size(), 4U);
    EXPECT_EQ(asked()[2], "tira 1");
    EXPECT_EQ(asked()[3], "cria 1 1920x1080");
}

TEST_F(ServiceTest, DesligaQuemMandaOutraCoisa) {
    const std::string text(200, 'x');
    DWORD size = 0;
    // Pode falhar aqui mesmo, se o serviço desligar antes de tudo chegar.
    ::WriteFile(client_.get(), text.data(), static_cast<DWORD>(text.size()), &size, nullptr);
    char answer = 0;
    EXPECT_EQ(::ReadFile(client_.get(), &answer, 1, &size, nullptr), 0);
}

} // namespace
} // namespace md::win
