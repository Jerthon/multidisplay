// Programas do sistema, chamados sem shell: nenhum argumento é interpretado como comando.
#include "process.hpp"

#include <array>
#include <csignal>
#include <cstdlib>
#include <format>
#include <sstream>

#include <fcntl.h>
#include <poll.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

#include "md/linux/portal.hpp"

extern char** environ;

namespace md {
namespace {

constexpr std::size_t kMaxOutput = std::size_t{1024} * 1024;

// Inicia o programa com entrada e erros em /dev/null. `output` recebe a saída padrão.
pid_t spawn(const std::vector<std::string>& arguments, int output) {
    std::vector<char*> argv;
    argv.reserve(arguments.size() + 1);
    for (const std::string& argument : arguments)
        argv.push_back(const_cast<char*>(argument.c_str()));
    argv.push_back(nullptr);
    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_addopen(&actions, STDIN_FILENO, "/dev/null", O_RDONLY, 0);
    posix_spawn_file_actions_addopen(&actions, STDERR_FILENO, "/dev/null", O_WRONLY, 0);
    if (output >= 0) {
        posix_spawn_file_actions_adddup2(&actions, output, STDOUT_FILENO);
    } else {
        posix_spawn_file_actions_addopen(&actions, STDOUT_FILENO, "/dev/null", O_WRONLY, 0);
    }
    // O agente segura os sinais de encerramento para tratá-los em ordem. Herdado, isso faria os
    // ajustes do sistema ignorarem o pedido de sair e atrasarem o fim da sessão da pessoa.
    posix_spawnattr_t attributes;
    posix_spawnattr_init(&attributes);
    sigset_t held;
    sigemptyset(&held);
    posix_spawnattr_setsigmask(&attributes, &held);
    sigset_t ignored;
    sigemptyset(&ignored);
    sigaddset(&ignored, SIGPIPE);
    posix_spawnattr_setsigdefault(&attributes, &ignored);
    posix_spawnattr_setflags(&attributes, POSIX_SPAWN_SETSIGMASK | POSIX_SPAWN_SETSIGDEF);
    pid_t child = -1;
    const int result = posix_spawnp(&child, argv[0], &actions, &attributes, argv.data(), environ);
    posix_spawnattr_destroy(&attributes);
    posix_spawn_file_actions_destroy(&actions);
    return result == 0 ? child : -1;
}

} // namespace

// Um programa que não termina no prazo é encerrado: nenhum deles pode prender o agente.
std::optional<std::string> runProgram(const std::vector<std::string>& arguments, Micros timeout) {
    int ends[2];
    if (pipe2(ends, O_CLOEXEC) != 0) return std::nullopt;
    const UniqueFd reader(ends[0]);
    UniqueFd writer(ends[1]);
    const pid_t child = spawn(arguments, writer.get());
    writer.reset();
    if (child < 0) return std::nullopt;

    const Micros limit = SteadyClock::instance().now() + timeout;
    std::string output;
    bool finished = false;
    std::array<char, 4096> chunk{};
    while (!finished && output.size() < kMaxOutput) {
        const auto left =
            std::chrono::duration_cast<Millis>(limit - SteadyClock::instance().now()).count();
        pollfd set{reader.get(), POLLIN, 0};
        if (left <= 0 || poll(&set, 1, static_cast<int>(left)) <= 0) break;
        const ssize_t size = ::read(reader.get(), chunk.data(), chunk.size());
        if (size > 0) output.append(chunk.data(), static_cast<std::size_t>(size));
        finished = size <= 0;
    }
    if (!finished) ::kill(child, SIGKILL);
    int status = 0;
    ::waitpid(child, &status, 0);
    if (!finished || !WIFEXITED(status) || WEXITSTATUS(status) != 0) return std::nullopt;
    return output;
}

bool hasProgram(const std::string& name) {
    const char* path = std::getenv("PATH");
    std::istringstream directories(path != nullptr ? path : "/usr/bin");
    for (std::string directory; std::getline(directories, directory, ':');) {
        if (::access(std::format("{}/{}", directory, name).c_str(), X_OK) == 0) return true;
    }
    return false;
}

bool launchProgram(const std::vector<std::string>& arguments) {
    if (!hasProgram(arguments.front())) return false;
    // O setsid devolve o controle na hora e o programa sobrevive ao agente. Ele não herda um canal
    // de saída: só terminaria de ser lido quando o programa fechasse.
    std::vector<std::string> detached{"setsid", "--fork"};
    detached.insert(detached.end(), arguments.begin(), arguments.end());
    const pid_t child = spawn(detached, -1);
    int status = 0;
    return child > 0 && ::waitpid(child, &status, 0) == child && WIFEXITED(status) &&
           WEXITSTATUS(status) == 0;
}

} // namespace md
