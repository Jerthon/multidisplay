// Programas do sistema iniciados pelo agente.
#include <csignal>
#include <format>
#include <string>

#include <gtest/gtest.h>

#include "process.hpp"

using namespace md;

namespace {

// Se a máscara do processo filho, lida no /proc dele, contém o sinal.
bool childHas(const char* mask, int signal) {
    const auto line =
        runProgram({"grep", std::format("^{}:", mask), "/proc/self/status"}, Micros{5'000'000});
    if (!line) {
        ADD_FAILURE() << "o programa não respondeu";
        return false;
    }
    const auto bits = std::stoull(line->substr(line->find(':') + 1), nullptr, 16);
    return (bits >> (signal - 1) & 1U) != 0;
}

} // namespace

TEST(ProcessTest, ProgramaAbertoObedeceAoPedidoDeSair) {
    // Como o agente faz ao iniciar.
    sigset_t held;
    sigset_t before;
    sigemptyset(&held);
    sigaddset(&held, SIGTERM);
    pthread_sigmask(SIG_BLOCK, &held, &before);
    const auto handler = std::signal(SIGPIPE, SIG_IGN);

    EXPECT_FALSE(childHas("SigBlk", SIGTERM));
    EXPECT_FALSE(childHas("SigIgn", SIGPIPE));

    std::signal(SIGPIPE, handler);
    pthread_sigmask(SIG_SETMASK, &before, nullptr);
}

TEST(ProcessTest, ProgramaLentoEInterrompidoNoPrazo) {
    const Micros start = SteadyClock::instance().now();
    EXPECT_FALSE(runProgram({"sleep", "30"}, Micros{200'000}));
    EXPECT_LT(SteadyClock::instance().now() - start, Micros{5'000'000});
}

TEST(ProcessTest, AbrirUmProgramaNaoEsperaEleTerminar) {
    const Micros start = SteadyClock::instance().now();
    EXPECT_TRUE(launchProgram({"sleep", "3"}));
    EXPECT_LT(SteadyClock::instance().now() - start, Micros{1'500'000});
}

TEST(ProcessTest, FalhaOuAusenciaNaoDevolvemNada) {
    EXPECT_FALSE(runProgram({"false"}, Micros{5'000'000}));
    EXPECT_FALSE(runProgram({"multidisplay-nao-existe"}, Micros{5'000'000}));
    EXPECT_FALSE(launchProgram({"multidisplay-nao-existe"}));
}
