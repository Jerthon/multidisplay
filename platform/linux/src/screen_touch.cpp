#include "md/linux/screen_touch.hpp"

#include <cstdlib>
#include <filesystem>
#include <utility>

#include <sys/stat.h>

#include "desktop.hpp"
#include "kwin_touch.hpp"
#include "md/linux/eis_touch.hpp"

namespace md {
namespace {

// Verdadeiro se o programa foi instalado com a sessão gráfica já aberta. A versão que rodava antes
// pode ter deixado o KWin preso, e a pessoa teria de sair da sessão para o toque voltar.
bool installedDuringSession() {
    const char* runtime = std::getenv("XDG_RUNTIME_DIR");
    const char* display = std::getenv("WAYLAND_DISPLAY");
    if (runtime == nullptr || display == nullptr) return false;
    struct stat program{};
    struct stat session{};
    const std::filesystem::path socket = std::filesystem::path(runtime) / display;
    return ::stat("/proc/self/exe", &program) == 0 && ::stat(socket.c_str(), &session) == 0 &&
           program.st_ctim.tv_sec > session.st_ctim.tv_sec;
}

} // namespace

std::unique_ptr<ScreenTouch> ScreenTouch::open(UniqueFd channel, std::string mappingId,
                                               Changed changed) {
    if (!runningOn("KDE")) {
        return std::make_unique<EisTouch>(std::move(channel), std::move(mappingId),
                                          std::move(changed));
    }
    // Um só, como o KWin. A versão de antes dava a cada toque um número novo, e a de agora só passa dos
    // primeiros com vários dedos encostados.
    static const bool updated = installedDuringSession();
    static KwinFingers fingers(updated ? 1 : 10, updated ? 2'000 : 13);
    return std::make_unique<KwinTouch>(std::move(channel), std::move(mappingId), fingers,
                                       std::move(changed));
}

} // namespace md
