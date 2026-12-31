// Última mudança de uma tela parada: cada toque muda só um canto da janela, enquanto a outra tela
// se mexe e o computador engasga bem na hora. O aparelho precisa acabar mostrando o mesmo que ela.
#include <csignal>
#include <cstdint>
#include <format>
#include <fstream>
#include <string>
#include <thread>
#include <utility>

#include <unistd.h>

#include "full_session.hpp"

using namespace md;
using namespace md::test;

namespace {

constexpr Size kPanel{1280, 800};
constexpr int kTouches = 12;
constexpr int kSweep = 24;
constexpr int kFrozen = 40;

// Congela este processo em trancos, como faria um computador sem processador livre.
void stutter() {
    run(std::format("(for i in 1 2 3 4 5 6; do kill -STOP {0}; sleep 0.12; kill -CONT {0}; "
                    "sleep 0.012; done) &",
                    ::getpid()));
}

// Um tranco só, que termina antes de esta função voltar.
void hiccup() {
    run(std::format("kill -STOP {0}; sleep 0.06; kill -CONT {0}", ::getpid()));
}

pid_t desktopProcess() {
    constexpr const char* kFound = "/tmp/desktop.pid";
    run(std::format("pgrep -ox {} | tee {}", onGnome() ? "gnome-shell" : "kwin_wayland", kFound));
    pid_t process = 0;
    std::ifstream(kFound) >> process;
    return process;
}

// Congela a área de trabalho por um instante, daqui a pouco e sem esperar que ela volte.
std::jthread freezeDesktop(pid_t desktop, Millis delay) {
    return std::jthread([desktop, delay] {
        std::this_thread::sleep_for(delay);
        ::kill(desktop, SIGSTOP);
        std::this_thread::sleep_for(Millis{90});
        ::kill(desktop, SIGCONT);
    });
}

// Um dedo que diz se a janela percebeu cada toque.
class Finger {
  public:
    explicit Finger(FullSession& session) : session_(session), epoch_(epoch()) {}

    // Se o computador para por tanto tempo que a sessão se suspende, nenhum toque vale até chegar
    // uma imagem nova, de propósito: a pessoa tocaria em uma antiga. Esse toque se repete.
    bool tap(PointF at) {
        const std::size_t before = windowReport().landings.size();
        session_.phone.engine().touch({{1, TouchPhase::Down, at}});
        std::this_thread::sleep_for(Millis{30});
        session_.phone.engine().touch({{1, TouchPhase::Up, at}});
        if (eventually([&] { return windowReport().landings.size() > before; }, 2'000)) return true;
        const std::uint32_t last = std::exchange(epoch_, epoch());
        if (epoch_ == last) return false;
        std::printf("        a sessão se suspendeu; o toque se repete\n");
        return tap(at);
    }

  private:
    // Espera o toque estar ligado e diz a época dele, que muda a cada vez que ele liga.
    [[nodiscard]] std::uint32_t epoch() {
        std::uint32_t current = 0;
        session_.seen.wait([&] {
            const FeatureStatus& touch = session_.snapshot.features[index(Feature::Touch)];
            current = touch.epoch;
            return touch.state == FeatureState::On;
        });
        return current;
    }

    FullSession& session_;
    std::uint32_t epoch_;
};

} // namespace

int main() {
    FullSession session(kPanel);
    if (!check(session.pair(), "sessão aberta, com imagem")) return 1;
    if (!check(session.openWindow("interruptor"), "a janela ocupa a segunda tela")) return 1;
    session.setFeature(Feature::Touch, true);
    check(session.seen.wait([&] {
        return session.snapshot.features[index(Feature::Touch)].state == FeatureState::On;
    }),
          "toque ligado");
    if (std::system("touch_window principal movimento > /tmp/principal.log 2>&1 &") != 0) return 1;
    std::this_thread::sleep_for(Millis{1'500});

    const PointF at{kPanel.width / 2.0, kPanel.height / 2.0};
    Finger finger(session);
    int landed = 0;
    int shown = 0;
    double slowest = 0;
    for (int i = 0; i < kTouches; ++i) {
        stutter();
        if (!finger.tap(at)) continue;
        ++landed;
        const Micros start = SteadyClock::instance().now();
        // Um toque repetido pode chegar duas vezes, e a janela muda de cor a cada um.
        const auto agrees = [&] {
            const bool lit = windowReport().landings.size() % 2 == 1;
            return (session.phone.colorAt(10, 10)[0] > 128) == lit;
        };
        if (eventually(agrees, 2'500)) {
            ++shown;
            slowest = std::max(slowest, elapsedMs(start));
        } else {
            std::printf("        a mudança %d não chegou\n", i + 1);
        }
        std::this_thread::sleep_for(Millis{700}); // a tela descansa entre um engasgo e outro
    }
    check(landed == kTouches, std::format("{} de {} toques chegam à janela", landed, kTouches));
    check(shown == landed, std::format("{} de {} mudanças isoladas aparecem no aparelho, a mais "
                                       "lenta em {:.0f} ms",
                                       shown, landed, slowest));
    // A imagem é pedida de novo uns 300 ms depois do tranco, e por um instante não há dispositivo de
    // toque. O dedo que encosta bem nessa hora espera, mas não se perde.
    int kept = 0;
    for (int i = 0; i < kSweep; ++i) {
        hiccup();
        std::this_thread::sleep_for(Millis{280 + 5 * i});
        if (finger.tap(at)) {
            ++kept;
        } else {
            std::printf("        perdeu-se o toque dado %d ms depois do tranco\n", 280 + 5 * i);
        }
        std::this_thread::sleep_for(Millis{200});
    }
    check(kept == kSweep,
          std::format("{} de {} toques chegam mesmo durante o pedido da imagem", kept, kSweep));
    // Sem esperar o ambiente, "encostou" e "saiu" chegariam juntos à janela, ou o dispositivo seria
    // trocado antes de ele entregar a saída. Nos dois casos o programa tocado guarda um dedo preso.
    // O congelamento começa ora antes de ele ler "encostou", ora entre a leitura e a entrega.
    const pid_t desktop = desktopProcess();
    if (!check(desktop > 0, "a área de trabalho pode ser congelada")) return 1;
    int clean = 0;
    for (int i = 0; i < kFrozen; ++i) {
        if (i % 2 == 0) {
            hiccup();
            std::this_thread::sleep_for(Millis{280});
        }
        const std::jthread frozen = freezeDesktop(desktop, Millis{i * 5 % 28});
        std::this_thread::sleep_for(Millis{10});
        if (finger.tap(at) && eventually([] { return windowReport().pressed.empty(); })) ++clean;
        std::this_thread::sleep_for(Millis{200});
    }
    check(
        clean == kFrozen,
        std::format("{} de {} toques entram e saem com a área de trabalho parada", clean, kFrozen));
    check(session.leave(), "sessão encerrada, sem tela virtual sobrando");
    return failures == 0 ? 0 : 1;
}
