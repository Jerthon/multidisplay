#include "../process.hpp"

#include <csignal>
#include <cstdlib>
#include <string_view>

#include <fcntl.h>
#include <sys/resource.h>
#include <unistd.h>

namespace md::process {
namespace {

// Bem mais do que a despedida e a remoção da tela costumam levar.
constexpr unsigned kExitLimitSeconds = 8;

sigset_t exitSignals() {
    sigset_t signals;
    sigemptyset(&signals);
    for (const int signal : {SIGINT, SIGTERM, SIGHUP}) sigaddset(&signals, signal);
    return signals;
}

// Só pode usar o que é seguro dentro de um tratador de sinal.
void leaveNow(int /*signal*/) {
    constexpr std::string_view kNotice =
        "[aviso] agente: um serviço do sistema não respondeu; encerrando sem esperar por ele\n";
    (void)!::write(STDERR_FILENO, kNotice.data(), kNotice.size());
    ::_exit(0);
}

} // namespace

// A saída normal basta: o prazo de limitExit() continua valendo até o fim.
void leave() {}

void prepare() {
    // PR_SET_DUMPABLE faria o mesmo, mas impede o portal de identificar o programa.
    const rlimit none{0, 0};
    ::setrlimit(RLIMIT_CORE, &none);
    // Tratados em waitForExit(), e não em um retorno assíncrono, para o encerramento ser ordenado.
    const sigset_t signals = exitSignals();
    pthread_sigmask(SIG_BLOCK, &signals, nullptr);
    std::signal(SIGPIPE, SIG_IGN);
}

void waitForExit() {
    const sigset_t signals = exitSignals();
    int received = 0;
    sigwait(&signals, &received);
}

void requestExit() {
    ::kill(::getpid(), SIGTERM);
}

void limitExit() {
    std::signal(SIGALRM, leaveNow);
    ::alarm(kExitLimitSeconds);
}

std::filesystem::path configDirectory() {
    const char* home = std::getenv("HOME");
    const std::filesystem::path base(home != nullptr ? home : "");
#ifdef __APPLE__
    const std::filesystem::path path = base / "Library/Application Support/MultiDisplay";
#else
    const char* config = std::getenv("XDG_CONFIG_HOME");
    const std::filesystem::path path =
        (config != nullptr && *config == '/' ? std::filesystem::path(config) : base / ".config") /
        "multidisplay";
#endif
    std::error_code error;
    std::filesystem::create_directories(path, error);
    std::filesystem::permissions(path, std::filesystem::perms::owner_all, error);
    return path;
}

// Grava ao lado e troca o nome: se a energia cair, fica o arquivo antigo ou o novo, nunca metade.
bool replaceFile(const std::filesystem::path& path, const std::string& content) {
    const std::string temporary = path.string() + ".novo";
    const int file = ::open(temporary.c_str(), O_CREAT | O_WRONLY | O_TRUNC | O_CLOEXEC, 0600);
    if (file < 0) return false;
    const bool written =
        ::write(file, content.data(), content.size()) == static_cast<ssize_t>(content.size()) &&
        ::fsync(file) == 0;
    ::close(file);
    if (written && ::rename(temporary.c_str(), path.c_str()) == 0) return true;
    ::unlink(temporary.c_str());
    return false;
}

} // namespace md::process
