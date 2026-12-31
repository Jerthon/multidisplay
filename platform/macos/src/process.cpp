#include "process.hpp"

#include <array>
#include <climits>
#include <csignal>
#include <cstdint>
#include <filesystem>
#include <system_error>
#include <thread>

#include <crt_externs.h>
#include <fcntl.h>
#include <mach-o/dyld.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

namespace md {
namespace {

constexpr Millis kStep{10};

} // namespace

pid_t startProgram(const std::vector<std::string>& arguments, int channel) {
    std::vector<char*> argv;
    argv.reserve(arguments.size() + 1);
    for (const std::string& argument : arguments) {
        argv.push_back(const_cast<char*>(argument.c_str()));
    }
    argv.push_back(nullptr);
    posix_spawn_file_actions_t actions{};
    posix_spawn_file_actions_init(&actions);
    for (const int standard : {STDIN_FILENO, STDOUT_FILENO}) {
        if (channel >= 0) {
            posix_spawn_file_actions_adddup2(&actions, channel, standard);
        } else {
            posix_spawn_file_actions_addopen(&actions, standard, "/dev/null", O_RDWR, 0);
        }
    }
    posix_spawn_file_actions_addinherit_np(&actions, STDERR_FILENO);
    // O agente segura os sinais de encerramento para tratá-los em ordem. Herdado, isso faria o programa
    // ignorar o pedido de sair.
    posix_spawnattr_t attributes{};
    posix_spawnattr_init(&attributes);
    sigset_t held{};
    sigemptyset(&held);
    posix_spawnattr_setsigmask(&attributes, &held);
    sigset_t ignored{};
    sigemptyset(&ignored);
    sigaddset(&ignored, SIGPIPE);
    posix_spawnattr_setsigdefault(&attributes, &ignored);
    // Fora o que foi dito acima, nenhum descritor passa para ele: nem os da rede, nem os do cofre.
    constexpr int kFlags =
        POSIX_SPAWN_CLOEXEC_DEFAULT | POSIX_SPAWN_SETSIGMASK | POSIX_SPAWN_SETSIGDEF;
    posix_spawnattr_setflags(&attributes, static_cast<short>(kFlags));
    pid_t child = -1;
    const int result =
        posix_spawn(&child, argv[0], &actions, &attributes, argv.data(), *_NSGetEnviron());
    posix_spawnattr_destroy(&attributes);
    posix_spawn_file_actions_destroy(&actions);
    return result == 0 ? child : -1;
}

std::string programBeside(std::string_view name) {
    std::array<char, PATH_MAX> own{};
    auto size = static_cast<std::uint32_t>(own.size());
    if (_NSGetExecutablePath(own.data(), &size) != 0) return {};
    std::error_code error;
    const auto program = std::filesystem::canonical(own.data(), error);
    return error ? std::string() : (program.parent_path() / name).string();
}

bool endProgram(pid_t child, Micros patience) {
    const Micros limit = SteadyClock::instance().now() + patience;
    int status = 0;
    while (::waitpid(child, &status, WNOHANG) == 0) {
        if (SteadyClock::instance().now() > limit) {
            ::kill(child, SIGKILL);
            ::waitpid(child, &status, 0);
            return false;
        }
        std::this_thread::sleep_for(kStep);
    }
    return WIFEXITED(status) && WEXITSTATUS(status) == 0;
}

} // namespace md
