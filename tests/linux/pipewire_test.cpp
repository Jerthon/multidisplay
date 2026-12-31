// Conexão com o PipeWire, sem um PipeWire de verdade do outro lado.
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <future>
#include <stdexcept>
#include <string>
#include <thread>

#include <gtest/gtest.h>
#include <pipewire/impl-module.h>
#include <pipewire/thread-loop.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include "md/linux/pipewire_nodes.hpp"

using namespace md;

namespace {

std::atomic<int> threads{0};
std::jthread late;

// Uma sessão só do teste, em que o servidor de mídia, quando existe, atende e não diz nada.
class MuteServer {
  public:
    MuteServer() {
        if (mkdtemp(folder_.data()) == nullptr) throw std::runtime_error("sem pasta temporária");
        setenv("PIPEWIRE_RUNTIME_DIR", folder_.c_str(), 1);
    }
    ~MuteServer() {
        if (service_ >= 0) close(service_);
        std::filesystem::remove_all(folder_);
    }
    MuteServer(const MuteServer&) = delete;
    MuteServer& operator=(const MuteServer&) = delete;

    void listen() {
        service_ = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
        sockaddr_un address{};
        address.sun_family = AF_UNIX;
        (folder_ + "/pipewire-0").copy(address.sun_path, sizeof(address.sun_path) - 1);
        ASSERT_EQ(bind(service_, reinterpret_cast<const sockaddr*>(&address), sizeof(address)), 0);
        ASSERT_EQ(::listen(service_, 4), 0);
    }

  private:
    std::string folder_ = std::filesystem::temp_directory_path() / "multidisplay-XXXXXX";
    int service_ = -1;
};

} // namespace

// O ligador, com a opção --wrap, troca por estas as duas funções do PipeWire que a conexão usa, e é
// ele quem impõe os nomes.
// NOLINTBEGIN(bugprone-reserved-identifier,cert-dcl37-c,cert-dcl51-cpp)
extern "C" int __real_pw_thread_loop_start(pw_thread_loop* loop);
extern "C" int __wrap_pw_thread_loop_start(pw_thread_loop* loop);
extern "C" pw_impl_module* __wrap_pw_context_load_module(pw_context* context, const char* name,
                                                         const char* arguments,
                                                         pw_properties* properties);

// Um computador ocupado: a thread demora a começar.
extern "C" int __wrap_pw_thread_loop_start(pw_thread_loop* loop) {
    late = std::jthread([loop] {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        ++threads;
        __real_pw_thread_loop_start(loop);
    });
    return 0;
}

// O módulo de tempo real procuraria o RTKit, que não existe aqui.
extern "C" pw_impl_module* __wrap_pw_context_load_module(pw_context* /*context*/,
                                                         const char* /*name*/,
                                                         const char* /*arguments*/,
                                                         pw_properties* /*properties*/) {
    return nullptr;
}
// NOLINTEND(bugprone-reserved-identifier,cert-dcl37-c,cert-dcl51-cpp)

// Desligada enquanto ainda começa, a thread pode perder o aviso e prender para sempre quem a
// espera.
TEST(PipeWireHost, SoSegueComAThreadDePe) {
    MuteServer server;
    EXPECT_EQ(PipeWireHost::connect(), nullptr);
    EXPECT_EQ(threads, 0) << "sem o serviço, não há o que ligar";

    server.listen();
    const auto host = PipeWireHost::connect();
    EXPECT_NE(host, nullptr);
    EXPECT_EQ(threads, 1);
    late.join();
}

// Um servidor travado seguraria a tela que está abrindo e, com ela, as dos outros aparelhos.
TEST(PipeWireNodes, ServidorMudoNaoPrendeQuemPergunta) {
    MuteServer server;
    EXPECT_FALSE(openPipeWire().valid());
    EXPECT_EQ(serialOf(42), "");

    server.listen();
    EXPECT_TRUE(openPipeWire().valid());
    auto answer = std::async(std::launch::async, [] { return serialOf(42); });
    ASSERT_EQ(answer.wait_for(std::chrono::seconds(10)), std::future_status::ready);
    EXPECT_EQ(answer.get(), "");
}
