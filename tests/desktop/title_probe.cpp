// Dedos que se perdem sobre a barra de título de uma janela no KDE: os toques seguintes precisam
// chegar aos programas de qualquer jeito (decisão 0015). Com o nome de um caso, roda só ele. A falha
// não passa sozinha, e um caso reprovado leva junto os que vêm depois.
#include <algorithm>
#include <array>
#include <atomic>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>

#include <sys/wait.h>

#include "granted_screen.hpp"
#include "md/linux/eis_touch.hpp"
#include "md/linux/screen_touch.hpp"
#include "md/linux/video.hpp"
#include "probe.hpp"

using namespace md;
using namespace md::test;

namespace {

constexpr Size kDisplay{1280, 800};
constexpr PointF kContent{0.5, 0.5};
constexpr int kTaps = 5;

using Open =
    std::function<std::unique_ptr<ScreenTouch>(UniqueFd, std::string, ScreenTouch::Changed)>;

void pause(int milliseconds) {
    std::this_thread::sleep_for(Millis{milliseconds});
}

// Sem isto não há o que conferir.
void require(bool ok, std::string_view what) {
    if (!check(ok, what)) std::_Exit(1);
}

// A tela de um aparelho, com uma janela comum maximizada nela.
class Stage {
  public:
    explicit Stage(const Open& open = &ScreenTouch::open) : granted_(true) {
        require(granted_.grant && granted_.grant->eis.valid(), "saída virtual e toque concedidos");
        ScreenGrant& grant = *granted_.grant;
        encoder_ = ScreenEncoder::start(granted_.source, *findEncoder(),
                                        {kDisplay, kDisplay, 60, 8'000'000},
                                        {.frame = [this](Bytes&&, Micros, bool) { seen_ = true; },
                                         .congested = [] { return false; },
                                         .failed = [] { std::puts("pipeline falhou"); },
                                         .dismissed = [] { return false; }});
        require(eventually([this] { return seen_.load(); }, 6'000), "primeiro quadro");
        touch_ =
            open(std::move(grant.eis), grant.mappingId, [this](bool ready) { ready_ = ready; });
        waitTouch();
        openWindow();
    }
    // Na ordem do agente: a captura acaba primeiro, e com ela a saída pode sumir.
    ~Stage() {
        closeWindow();
        touch_->hold(ScreenTouch::Change::Picture, true);
        encoder_.reset();
        touch_.reset();
    }
    Stage(const Stage&) = delete;
    Stage& operator=(const Stage&) = delete;

    void waitTouch() const {
        require(eventually([this] { return ready_.load(); }, 4'000), "região de toque pronta");
    }
    // Uma janela nova nasce maximizada na tela tocada por último.
    void openWindow() {
        closeWindow();
        press(0, kContent);
        lift(0);
        pause(200);
        const std::string start =
            std::format("touch_window moldura saida={} > {} 2>&1 &", output(), log());
        if (std::system(start.c_str()) != 0) std::_Exit(1);
        const auto settled = [this] {
            const WindowReport report = seen();
            return report.home == output() && report.size.width == kDisplay.width &&
                   report.size.height < kDisplay.height;
        };
        require(eventually(settled, 6'000), "janela maximizada, com barra de título");
        pause(300);
    }

    // Espera a vez, como faz TouchReceiver.
    void press(std::uint8_t id, PointF at) const {
        while (!touch_->ready(TouchPhase::Down)) pause(5);
        touch_->down(id, at);
        touch_->frame();
        pause(40);
    }
    void drag(std::uint8_t id, PointF from, PointF to) const {
        constexpr int kSteps = 20;
        for (int i = 1; i <= kSteps; ++i) {
            const double done = static_cast<double>(i) / kSteps;
            touch_->move(id, {from.x + (to.x - from.x) * done, from.y + (to.y - from.y) * done});
            touch_->frame();
            pause(16);
        }
    }
    void lift(std::uint8_t id) const {
        touch_->up(id);
        touch_->frame();
    }
    void cancel(std::uint8_t id) const {
        touch_->cancel(id);
        touch_->frame();
    }
    // Quantos toques, um abaixo do outro, chegam à janela.
    [[nodiscard]] int reached(PointF at = kContent) const {
        int landed = 0;
        for (int i = 0; i < kTaps; ++i) {
            const std::size_t before = seen().landings.size();
            press(0, {at.x, at.y + i * 0.05});
            lift(0);
            landed += eventually([&] { return seen().landings.size() > before; }, 1'000) ? 1 : 0;
        }
        return landed;
    }
    [[nodiscard]] WindowReport seen() const { return windowReport(log().c_str()); }
    [[nodiscard]] PointF bar() const {
        return {0.3, (kDisplay.height - seen().size.height) / 2.0 / kDisplay.height};
    }

  private:
    [[nodiscard]] const std::string& output() const { return granted_.grant->mappingId; }
    [[nodiscard]] std::string log() const { return std::format("/dev/shm/{}.log", output()); }
    void closeWindow() const { run(std::format("pkill -f '[s]aida={}'", output())); }

    GrantedScreen granted_;
    std::atomic<bool> seen_{false};
    std::atomic<bool> ready_{false};
    ScreenEncoder::Handle encoder_;
    std::unique_ptr<ScreenTouch> touch_;
};

// Como quem muda a posição do monitor nas configurações do sistema.
void moveMonitor() {
    static int top = 0;
    top = top == 0 ? 900 : 0;
    require(
        run(std::format("kscreen-doctor output.$(kscreen-doctor -j | python3 -c 'import json, sys;"
                        " print(next(o[\"name\"] for o in json.load(sys.stdin)[\"outputs\"]"
                        " if \"xdp\" not in o[\"name\"]))').position.0,{}",
                        top)),
        "o monitor mudou de lugar");
    pause(700);
}

// Como em um computador sem fôlego: ao voltar, ele trata de uma vez tudo o que chegou.
void freezeKwin(int milliseconds) {
    run(std::format("pkill -STOP kwin_wayland; (sleep {}; pkill -CONT kwin_wayland) &",
                    milliseconds / 1000.0));
}

// Logo em seguida e mais tarde: meio segundo depois de tocada na barra, a janela pode começar a se
// mover sozinha.
void verify(const Stage& stage, std::string_view after, PointF at = kContent) {
    const int soon = stage.reached(at);
    pause(700);
    const int later = stage.reached(at);
    check(soon == kTaps && later == kTaps,
          std::format("depois de {}, {} e mais {} de {} toques chegam à janela", after, soon, later,
                      kTaps));
}

using Scene = std::unique_ptr<Stage>;

void ordinary(Scene& stage) {
    stage->press(1, stage->bar());
    stage->lift(1);
    verify(*stage, "um toque comum na barra");
}

void cancelled(Scene& stage) {
    for (const auto& [at, name] : {std::pair{stage->bar(), "um dedo cancelado na barra"},
                                   std::pair{kContent, "um dedo cancelado na janela"}}) {
        stage->press(1, at);
        stage->cancel(1);
        verify(*stage, name);
    }
}

void dragged(Scene& stage) {
    const PointF end{0.4, 0.3};
    stage->press(1, stage->bar());
    stage->drag(1, stage->bar(), end);
    stage->cancel(1);
    verify(*stage, "uma janela arrastada por um dedo cancelado", {end.x, end.y + 0.1});

    // O segundo dedo se mexe primeiro, e o KWin entrega a janela a ele.
    stage->openWindow();
    stage->press(1, stage->bar());
    pause(700);
    stage->press(2, kContent);
    stage->drag(2, kContent, end);
    stage->cancel(1);
    verify(*stage, "uma janela arrastada com dois dedos cancelados", {end.x, end.y + 0.1});
    stage->openWindow();
}

void gesture(Scene& stage) {
    const PointF bar = stage->bar();
    stage->press(1, bar);
    stage->press(2, {bar.x + 0.05, bar.y + 0.05});
    stage->press(3, {bar.x + 0.1, bar.y + 0.05});
    for (std::uint8_t id = 1; id <= 3; ++id) stage->lift(id);
    verify(*stage, "um gesto de três dedos");
}

void rearranged(Scene& stage) {
    for (const auto& [at, name] : {std::pair{stage->bar(), "o monitor mudar com um dedo na barra"},
                                   std::pair{kContent, "o monitor mudar com um dedo na janela"}}) {
        stage->press(1, at);
        moveMonitor();
        stage->lift(1);
        stage->waitTouch();
        verify(*stage, name);
    }
}

void neighbours(Scene& stage) {
    Stage other;
    stage->waitTouch(); // a tela que chegou trocou o dispositivo desta
    stage->press(1, stage->bar());
    other.press(1, kContent);
    other.cancel(1);
    stage->lift(1);
    verify(other, "outro aparelho cancelar um dedo");
    verify(*stage, "cancelarem um dedo em outro aparelho");

    // Parado, o KWin acha os dois canais com o que ler, e a ordem é dele. Trocando os papéis, um dos
    // dois é sempre lido antes do que cancelou.
    int clicks = 0;
    for (const auto& [one, neighbour] : {std::pair{stage.get(), &other}, {&other, stage.get()}}) {
        neighbour->press(1, kContent);
        one->press(1, kContent);
        const int before = neighbour->seen().lifted;
        freezeKwin(200);
        one->cancel(1);
        pause(400);
        neighbour->lift(1);
        pause(700);
        clicks += neighbour->seen().lifted - before;
    }
    check(clicks == 0, "um dedo cancelado em um aparelho não vira clique no outro");
    verify(other, "os dedos dos dois serem cancelados juntos");
}

void reconnected(Scene& stage) {
    stage->press(1, stage->bar());
    stage.reset();
    stage = std::make_unique<Stage>();
    verify(*stage, "encerrar com o dedo na barra e conectar de novo");
}

// A janela tocada na barra começa a se mover quando o KWin vê que o meio segundo dela passou, e um
// dedo mostrado antes disso não a impede.
void frozen(Scene& stage) {
    freezeKwin(900);
    stage->press(1, stage->bar());
    stage->cancel(1);
    verify(*stage, "o KWin parar antes de um dedo cancelado na barra");
    stage->press(1, stage->bar());
    stage->cancel(1);
    pause(50);
    freezeKwin(900);
    verify(*stage, "o KWin parar depois de um dedo cancelado na barra");
}

void crashed(Scene& stage) {
    stage.reset();
    const int status = std::system("title_probe morrer");
    check((WIFSIGNALED(status) && WTERMSIG(status) == SIGKILL) ||
              (WIFEXITED(status) && WEXITSTATUS(status) == 128 + SIGKILL),
          "um agente morreu com o dedo na barra");
    run("pkill touch_window");
    check(std::system("title_probe comum") == 0, "o agente seguinte solta a barra");
    stage = std::make_unique<Stage>();
}

// O fim de cada dedo pede ao KWin uma confirmação. No GNOME, fechar a tela antes da resposta a um
// pedido igual derrubava o ambiente, e com ele a sessão da pessoa.
void closed(Scene& stage) {
    stage.reset();
    constexpr int kScreens = 24;
    int ready = 0;
    for (int i = 0; i < kScreens; ++i) {
        std::optional<GrantedScreen> granted(std::in_place, true);
        require(granted->grant.has_value(), "saída virtual concedida");
        std::atomic<bool> open{false};
        auto touch = ScreenTouch::open(std::move(granted->grant->eis), granted->grant->mappingId,
                                       [&open](bool now) { open = now; });
        ready += eventually([&open] { return open.load(); }) ? 1 : 0;
        // Parado, ele recebe de uma vez o toque, o pedido e o fechamento.
        if (i % 2 == 1) freezeKwin(100);
        touch->down(0, kContent);
        touch->up(0);
        touch->frame();
        if (i % 4 < 2) granted.reset();
    }
    check(
        ready == kScreens && run("pgrep kwin_wayland"),
        std::format("o KWin continua de pé depois de {} telas fechadas logo após um toque", ready));
    stage = std::make_unique<Stage>();
    verify(*stage, "tantas telas fechadas");
}

// A versão 0.2.0 pode ter deixado o KWin preso a um número qualquer. Quem instala a seguinte não
// deve precisar sair da sessão.
void inherited(Scene& stage) {
    stage.reset();
    const std::filesystem::path updated = "/tmp/title_probe-instalado-agora";
    std::filesystem::copy_file("/proc/self/exe", updated,
                               std::filesystem::copy_options::overwrite_existing);
    check(std::system("title_probe prender") == 0, "o KWin ficou preso pelo toque da libei");
    check(std::system((updated.string() + " comum").c_str()) == 0,
          "o programa instalado com a sessão aberta solta o que ficou preso");
    stage = std::make_unique<Stage>();
}

struct Case {
    std::string_view name;
    void (*play)(Scene&);
};
constexpr std::array<Case, 11> kCases{{{"comum", ordinary},
                                       {"cancelado", cancelled},
                                       {"arrastado", dragged},
                                       {"gesto", gesture},
                                       {"monitor", rearranged},
                                       {"vizinho", neighbours},
                                       {"reconexao", reconnected},
                                       {"congelado", frozen},
                                       {"queda", crashed},
                                       {"fechamento", closed},
                                       {"herdado", inherited}}};

} // namespace

int main(int argc, char** argv) {
    const std::string_view wanted = argc > 1 ? argv[1] : "";
    if (wanted == "morrer") {
        const Stage stage;
        stage.press(1, stage.bar());
        std::raise(SIGKILL);
    }
    if (wanted == "prender") {
        const Stage stage([](UniqueFd channel, std::string id, ScreenTouch::Changed changed) {
            return std::make_unique<EisTouch>(std::move(channel), std::move(id),
                                              std::move(changed));
        });
        stage.press(1, stage.bar());
        stage.cancel(1);
        const int landed = stage.reached();
        std::printf("        com a libei, %d de %d toques chegam\n", landed, kTaps);
        return landed == 0 ? 0 : 1;
    }
    Scene stage = std::make_unique<Stage>();
    check(stage->reached() == kTaps, "os toques chegam à janela");
    for (const auto& [name, play] : kCases) {
        if (wanted.empty() || wanted == name) play(stage);
    }
    return failures == 0 ? 0 : 1;
}
