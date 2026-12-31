// O caminho inteiro em uma área de trabalho de verdade: o motor do computador e os recursos do macOS de um
// lado, um aparelho simulado do outro, ligados por TCP, TLS e WebRTC.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <format>
#include <memory>
#include <span>
#include <sstream>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <CoreAudio/CoreAudio.h>
#include <gtest/gtest.h>
#include <sys/socket.h>
#include <unistd.h>

#include "checks.hpp"
#include "md/host/engine.hpp"
#include "md/macos/displays.hpp"
#include "md/macos/virtual_display.hpp"
#include "md/media/opus_codec.hpp"
#include "md/system/computer.hpp"
#include "md/system/test_tone.hpp"
#include "process.hpp"
#include "screen_access.hpp"
#include "simulated_device.hpp"

namespace md {
namespace {

using test::eventually;

constexpr Size kLandscape = test::SimulatedDevice::kPanel;
constexpr Size kPortrait = kLandscape.transposed();
// Um número que nenhum aparelho de verdade teria nos primeiros anos de uso.
constexpr std::int32_t kSpareNumber = kMaxDevices;
// Quanto o macOS pode levar para criar ou mudar uma tela, em milissegundos.
constexpr int kChangeMs = 10'000;

// Zero quando a tela não existe.
CGDirectDisplayID displayNamed(const std::string& name) {
    const std::vector<CGDirectDisplayID> all = displays::online();
    const auto found = std::ranges::find(all, name, displays::nameOf);
    return found == all.end() ? kCGNullDirectDisplay : *found;
}

// O tamanho na área de trabalho é o que separa uma escala da outra: os pixels são sempre os do aparelho.
bool looksLike(CGDirectDisplayID display, Size pixels, double scale) {
    // Pedir a lista é o que atualiza o resto em um processo sem janelas.
    (void)displays::online();
    const RectF area = displays::areaOf(display);
    return area.width == pixels.width / scale && area.height == pixels.height / scale;
}

// O que o macOS diz da tela e da principal, para uma falha contar o que aconteceu.
std::string seen(CGDirectDisplayID display) {
    (void)displays::online();
    const auto text = [](CGDirectDisplayID id) {
        const RectF area = displays::areaOf(id);
        return std::format("{}x{} em {},{}", area.width, area.height, area.x, area.y);
    };
    return std::format("a tela tem {}; a principal, {}", text(display), text(CGMainDisplayID()));
}

// Encostada na principal, no ponto pedido. Ao longo da borda, a distância entre os dois começos é a sobra
// toda, metade dela ou nada.
bool beside(CGDirectDisplayID display, Side side, Align align) {
    (void)displays::online();
    const RectF ours = displays::areaOf(display);
    const RectF main = displays::areaOf(CGMainDisplayID());
    const auto near = [](double a, double b) { return std::abs(a - b) <= 1.0; };
    const bool sideways = side == Side::Right || side == Side::Left;
    const double offset = sideways ? ours.y - main.y : ours.x - main.x;
    const double spare = sideways ? main.height - ours.height : main.width - ours.width;
    if (!near(offset, spare * static_cast<int>(align) / 2)) return false;
    switch (side) {
    case Side::Right: return near(ours.x, main.x + main.width);
    case Side::Left: return near(ours.x + ours.width, main.x);
    case Side::Above: return near(ours.y + ours.height, main.y);
    case Side::Below: return near(ours.y, main.y + main.height);
    }
    return false;
}

bool playsSound() {
    const AudioObjectPropertyAddress address{kAudioHardwarePropertyDefaultOutputDevice,
                                             kAudioObjectPropertyScopeGlobal,
                                             kAudioObjectPropertyElementMain};
    AudioObjectID device = kAudioObjectUnknown;
    UInt32 size = sizeof device;
    return AudioObjectGetPropertyData(kAudioObjectSystemObject, &address, 0, nullptr, &size,
                                      &device) == noErr &&
           device != kAudioObjectUnknown;
}

// A frequência de cada som, separados por silêncio, pela contagem de passagens por zero.
std::vector<double> pitchesIn(std::span<const float> samples) {
    constexpr float kAudible = 0.05F;
    constexpr std::size_t kSilence = kSampleRate / 20;
    constexpr double kShortest = 0.1; // segundos; menos que isto é um estalo
    struct Sound {
        std::size_t first = 0;
        std::size_t last = 0;
        int crossings = 0;
        bool positive = false;
    };
    std::vector<Sound> sounds;
    for (std::size_t i = 0; i < samples.size(); ++i) {
        if (std::abs(samples[i]) < kAudible) continue;
        const bool positive = samples[i] > 0;
        if (sounds.empty() || i - sounds.back().last > kSilence) {
            sounds.push_back({i, i, 0, positive});
        }
        Sound& sound = sounds.back();
        if (positive != sound.positive) ++sound.crossings;
        sound.positive = positive;
        sound.last = i;
    }
    std::vector<double> pitches;
    for (const Sound& sound : sounds) {
        const double seconds = static_cast<double>(sound.last - sound.first) / kSampleRate;
        if (seconds > kShortest) pitches.push_back(sound.crossings / 2.0 / seconds);
    }
    return pitches;
}

// O programa em que os toques caem, em outro processo, como os da pessoa.
class TouchWindow : public test::Observed {
  public:
    explicit TouchWindow(CGDirectDisplayID display) {
        std::array<int, 2> ends{-1, -1};
        if (::socketpair(AF_UNIX, SOCK_STREAM, 0, ends.data()) != 0) return;
        channel_ = ends[0];
        program_ = startProgram({MD_TOUCH_WINDOW, std::to_string(display)}, ends[1]);
        ::close(ends[1]);
        reader_ = std::thread([this] { listen(); });
    }
    ~TouchWindow() {
        if (channel_ < 0) return;
        ::shutdown(channel_, SHUT_WR); // é o sinal de sair
        if (program_ > 0) endProgram(program_, Micros{3'000'000});
        reader_.join();
        ::close(channel_);
    }

    // Só dentro de wait() ou de copy().
    PointF size;
    std::vector<PointF> presses;
    std::vector<PointF> drags;
    std::vector<PointF> releases;
    PointF scrolled;

    [[nodiscard]] std::vector<PointF> copy(std::vector<PointF> TouchWindow::* list) {
        return read([&] { return this->*list; });
    }

  private:
    void listen() {
        std::string pending;
        std::array<char, 1024> part{};
        for (ssize_t count = 0; (count = ::read(channel_, part.data(), part.size())) > 0;) {
            pending.append(part.data(), static_cast<std::size_t>(count));
            for (std::size_t end = 0; (end = pending.find('\n')) != std::string::npos;) {
                note(pending.substr(0, end));
                pending.erase(0, end + 1);
            }
        }
    }
    void note(const std::string& line) {
        std::istringstream words(line);
        std::string what;
        PointF at;
        words >> what >> at.x >> at.y;
        change([&] {
            if (what == "janela") size = at;
            if (what == "apertou") presses.push_back(at);
            if (what == "arrastou") drags.push_back(at);
            if (what == "soltou") releases.push_back(at);
            if (what == "rolou") scrolled = {scrolled.x + at.x, scrolled.y + at.y};
        });
    }

    int channel_ = -1;
    pid_t program_ = -1;
    std::thread reader_;
};

// ---- Só a tela ----

TEST(MacosVirtualDisplay, GiraEMudaDeEscalaSemSerRefeita) {
    if (!VirtualDisplay::supported()) GTEST_SKIP() << "este macOS não cria telas virtuais";
    const std::vector<CGDirectDisplayID> before = displays::online();
    auto display = VirtualDisplay::create(kSpareNumber, kLandscape, 1.0);
    ASSERT_TRUE(display);
    const CGDirectDisplayID id = display->id();
    EXPECT_EQ(displays::nameOf(id), std::format("multidisplay-{}", kSpareNumber));
    EXPECT_TRUE(eventually([&] { return looksLike(id, kLandscape, 1.0); }, kChangeMs));
    EXPECT_EQ(display->shape().scales, (std::vector<double>{1.0, 2.0}));

    ASSERT_TRUE(display->reshape(kPortrait, 1.0));
    EXPECT_TRUE(eventually([&] { return looksLike(id, kPortrait, 1.0); }, kChangeMs)) << seen(id);
    ASSERT_TRUE(display->reshape(kLandscape, 2.0));
    EXPECT_TRUE(eventually([&] { return looksLike(id, kLandscape, 2.0); }, kChangeMs)) << seen(id);
    EXPECT_EQ(display->shape().scale, 2.0);
    EXPECT_EQ(display->id(), id) << "refeita, ela perderia as janelas";
    EXPECT_FALSE(display->reshape({2560, 1600}, 1.0)) << "maior do que ela comporta";
    EXPECT_TRUE(display->alive());

    display.reset();
    EXPECT_EQ(displays::online(), before);
}

// ---- Sessão completa ----

class MacosSession : public testing::Test {
  protected:
    static constexpr const char* kOutput = "multidisplay-1"; // o primeiro aparelho deste computador

    void SetUp() override {
        if (!VirtualDisplay::supported()) GTEST_SKIP() << "este macOS não cria telas virtuais";
        if (!screenAllowed()) GTEST_SKIP() << "falta a permissão de gravar a tela";
        HostSettings settings;
        settings.displayName = "Mac de ensaio";
        computer_ = std::make_unique<Computer>();
        host_ = std::make_unique<HostEngine>(HostEngine::Config{
            *Identity::create(), "[]", [](const std::string&) { return true; }, settings,
            [this](std::int32_t number) { return computer_->platform(number); },
            [](const HostSettings&) {},
            [this](const HostSnapshot& now) {
                seen_.change([&] {
                    pairing_ = now.pairing;
                    if (!now.sessions.empty()) snapshot_ = now.sessions.front();
                });
            },
            [](std::int32_t) {}});
        listener_ =
            TcpListener::open({"127.0.0.1", 0}, {}, [this](auto channel, const std::string& peer) {
                host_->accept({std::move(channel), RouteKind::Lan, "127.0.0.1", peer});
            });
        ASSERT_TRUE(listener_);
        tablet_ = std::make_unique<test::SimulatedDevice>(VideoCodec{});
        host_->openPairing(listener_->endpoint());
        ASSERT_TRUE(seen_.wait([this] { return !pairing_.uri.empty(); }));
        tablet_->engine().connect(*Invite::parse(seen_.read([this] { return pairing_.uri; })));
        ASSERT_TRUE(seen_.wait([this] { return pairing_.asking; }));
        host_->answerPairing(true);
        ASSERT_TRUE(eventually([this] { return tablet_->decodedFrames > 0; }, 30'000))
            << "nenhuma imagem chegou ao aparelho";
        session_ = host_->session(tablet_->id());
        display_ = displayNamed(kOutput);
        ASSERT_NE(display_, kCGNullDirectDisplay);
        window_ = std::make_unique<TouchWindow>(display_);
        ASSERT_TRUE(window_->wait([this] { return window_->size.x > 0; }));
        ASSERT_TRUE(showsWindow());
    }

    // A janela de ensaio aparece inteira no aparelho.
    [[nodiscard]] bool showsWindow() {
        return eventually([this] { return tablet_->seesTestWindow(); }, kChangeMs);
    }
    [[nodiscard]] bool touchGranted() {
        return seen_.read([this] { return snapshot_.touchGranted; });
    }
    [[nodiscard]] bool turnOnTouch() {
        session_->setFeature(Feature::Touch, true);
        return tablet_->wait([this] { return tablet_->state(Feature::Touch) == FeatureState::On; });
    }
    // Um passo de um ou dois dedos, no ritmo de uma tela de toque.
    void touch(std::vector<TouchSample> samples) {
        tablet_->engine().touch(std::move(samples));
        std::this_thread::sleep_for(Millis{20});
    }

    std::unique_ptr<Computer> computer_;
    test::Observed seen_;
    SessionSnapshot snapshot_;
    PairingView pairing_;
    std::unique_ptr<HostEngine> host_;
    std::unique_ptr<TcpListener> listener_;
    std::unique_ptr<test::SimulatedDevice> tablet_;
    std::shared_ptr<HostSession> session_;
    CGDirectDisplayID display_ = kCGNullDirectDisplay;
    std::unique_ptr<TouchWindow> window_;
};

TEST_F(MacosSession, CadaToqueCaiNoLugarCerto) {
    if (!touchGranted()) GTEST_SKIP() << "falta a permissão de Acessibilidade";
    ASSERT_TRUE(turnOnTouch());
    std::vector<PointF> wanted;
    for (int i = 0; i < 16; ++i) {
        wanted.push_back(
            {kLandscape.width * (i % 4 + 0.5) / 4, kLandscape.height * (i / 4 + 0.5) / 4});
        touch({{1, TouchPhase::Down, wanted.back()}});
        touch({{1, TouchPhase::Up, wanted.back()}});
    }
    EXPECT_TRUE(window_->wait([&] { return window_->releases.size() >= wanted.size(); }));
    const std::vector<PointF> presses = window_->copy(&TouchWindow::presses);
    ASSERT_EQ(presses.size(), wanted.size());
    for (std::size_t i = 0; i < wanted.size(); ++i) {
        EXPECT_NEAR(presses[i].x, wanted[i].x, 1.0);
        EXPECT_NEAR(presses[i].y, wanted[i].y, 1.0);
    }
}

TEST_F(MacosSession, UmDedoArrastaDoisRolamENadaFicaPreso) {
    if (!touchGranted()) GTEST_SKIP() << "falta a permissão de Acessibilidade";
    ASSERT_TRUE(turnOnTouch());
    touch({{1, TouchPhase::Down, {400, 300}}});
    for (int step = 1; step <= 6; ++step) {
        touch({{1, TouchPhase::Move, {400.0 + 50 * step, 300.0 + 25 * step}}});
    }
    touch({{1, TouchPhase::Up, {700, 450}}});
    ASSERT_TRUE(window_->wait([this] { return window_->releases.size() == 1; }));
    ASSERT_EQ(window_->copy(&TouchWindow::presses).size(), 1U);
    EXPECT_NEAR(window_->copy(&TouchWindow::presses)[0].x, 400, 1.0);
    ASSERT_FALSE(window_->copy(&TouchWindow::drags).empty());
    EXPECT_NEAR(window_->copy(&TouchWindow::releases)[0].x, 700, 1.0);
    EXPECT_NEAR(window_->copy(&TouchWindow::releases)[0].y, 450, 1.0);

    touch({{1, TouchPhase::Down, {600, 400}}, {2, TouchPhase::Down, {900, 400}}});
    for (int step = 1; step <= 6; ++step) {
        const double y = 400.0 + 20 * step;
        touch({{1, TouchPhase::Move, {600, y}}, {2, TouchPhase::Move, {900, y}}});
    }
    touch({{1, TouchPhase::Up, {600, 520}}, {2, TouchPhase::Up, {900, 520}}});
    // Para baixo, como os dedos: a página vai com eles.
    EXPECT_TRUE(window_->wait([this] { return std::abs(window_->scrolled.y - 120) <= 2; }))
        << "rolou " << window_->read([this] { return window_->scrolled.y; });
    EXPECT_EQ(window_->copy(&TouchWindow::presses).size(), 1U) << "rolar não pode clicar";

    // A conexão cai com o botão apertado.
    touch({{1, TouchPhase::Down, {400, 300}}});
    touch({{1, TouchPhase::Move, {500, 300}}});
    ASSERT_TRUE(window_->wait([this] { return window_->presses.size() == 2; }));
    tablet_->engine().disconnect();
    EXPECT_TRUE(window_->wait([this] { return window_->releases.size() == 2; }));
    EXPECT_TRUE(eventually([] { return displayNamed(kOutput) == kCGNullDirectDisplay; }, kChangeMs))
        << "a tela continuou depois da despedida";
}

TEST_F(MacosSession, FicaNoLugarENaEscalaPedidos) {
    struct Wish {
        Side side;
        Align align;
        double scale;
    };
    constexpr std::array<Wish, 4> kWishes{{{Side::Left, Align::Center, 2.0},
                                           {Side::Above, Align::End, 2.0},
                                           {Side::Below, Align::Center, 1.0},
                                           {Side::Right, Align::Start, 1.0}}};
    for (const Wish& wish : kWishes) {
        SCOPED_TRACE(
            std::format("{} {} em {}", toString(wish.side), toString(wish.align), wish.scale));
        session_->arrange({wish.scale, Spot{wish.side, wish.align}});
        EXPECT_TRUE(eventually(
            [&] {
                return looksLike(display_, kLandscape, wish.scale) &&
                       beside(display_, wish.side, wish.align);
            },
            kChangeMs))
            << seen(display_);
        EXPECT_TRUE(showsWindow());
    }
    EXPECT_EQ(displayNamed(kOutput), display_) << "refeita, ela perderia as janelas";
}

TEST_F(MacosSession, GiraComOAparelho) {
    tablet_->engine().setPanel(kPortrait, 200);
    tablet_->engine().setView(kPortrait);
    EXPECT_TRUE(eventually([this] { return looksLike(display_, kPortrait, 1.0); }, kChangeMs))
        << seen(display_);
    // Em pé, a imagem deixa uma margem preta de cada lado da conferência.
    EXPECT_TRUE(eventually(
        [this] { return tablet_->seesTestWindow(kPortrait) && tablet_->colorAt(5, 25)[2] < 140; },
        kChangeMs));
    EXPECT_EQ(displayNamed(kOutput), display_) << "refeita, ela perderia as janelas";
}

// O agente fica aberto por dias, e a tela de antes não pode ser confundida com a de agora.
TEST_F(MacosSession, OutraSessaoNoMesmoProcessoAchaATela) {
    window_.reset();
    session_.reset();
    tablet_.reset();
    listener_.reset();
    host_.reset();
    computer_.reset();
    EXPECT_EQ(displayNamed(kOutput), kCGNullDirectDisplay);
    pairing_ = {};
    snapshot_ = {};
    SetUp();
    if (HasFatalFailure()) return;
    session_->arrange({1.0, Spot{Side::Below, Align::Center}});
    EXPECT_TRUE(
        eventually([this] { return beside(display_, Side::Below, Align::Center); }, kChangeMs))
        << seen(display_);
}

TEST_F(MacosSession, OSomDoComputadorTocaNoAparelho) {
    if (!playsSound()) GTEST_SKIP() << "este computador não tem saída de som";
    session_->setFeature(Feature::Playback, true);
    ASSERT_TRUE(tablet_->wait([this] { return tablet_->playing; }));
    // A captura leva um instante para abrir, e os primeiros bipes podem cair antes.
    std::vector<double> pitches;
    for (int attempt = 0; attempt < 4 && pitches.size() != 2; ++attempt) {
        (void)tablet_->takeHeard();
        const auto tone = TestTone::play("default");
        ASSERT_TRUE(tone);
        std::this_thread::sleep_for(Millis{2'500});
        pitches = pitchesIn(tablet_->takeHeard());
    }
    ASSERT_EQ(pitches.size(), 2U);
    EXPECT_NEAR(pitches[0], 660, 20);
    EXPECT_NEAR(pitches[1], 880, 20);
}

} // namespace
} // namespace md
