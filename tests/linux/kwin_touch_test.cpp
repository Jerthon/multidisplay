// Toque no KDE diante de um KWin simulado: a biblioteca que recebe os toques é a mesma do KWin de
// verdade, e as memórias dele que um dedo perdido estraga seguem o código dele.
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <gtest/gtest.h>
#include <libeis.h>
#include <poll.h>
#include <sys/socket.h>

#include "kwin_touch.hpp"

using namespace md;

namespace {

constexpr const char* kMonitor = "DP-1";
constexpr const char* kOutput = "Virtual-xdp-1";
constexpr const char* kOther = "Virtual-xdp-2"; // a tela de outro aparelho
constexpr RectF kScreen{1920, 0, 1280, 800};
constexpr double kTitleHeight = 30;
constexpr PointF kTitle{0.5, 0.01};
constexpr PointF kWindow{0.5, 0.5};
constexpr Millis kLimit{30'000}; // só pesa quando algo falha
constexpr Micros kDragTime{500'000};
constexpr Micros kGesturePause{250'000};

Micros clockNow() {
    return SteadyClock::instance().now();
}

// Atende os clientes só dentro de `serve()` e `catchUp()`. Fora deles, é um KWin congelado.
class FakeKwin {
  public:
    FakeKwin() = default;
    ~FakeKwin() {
        for (Client& client : clients_) release(client);
        std::ranges::for_each(channels_, eis_unref);
    }
    FakeKwin(const FakeKwin&) = delete;
    FakeKwin& operator=(const FakeKwin&) = delete;

    // Como no KWin, cada aparelho tem o próprio canal.
    UniqueFd connect() {
        eis* const channel = channels_.emplace_back(eis_new(nullptr));
        eis_log_set_handler(channel, [](eis*, eis_log_priority, const char*, eis_log_context*) {});
        eis_setup_backend_fd(channel);
        return UniqueFd(eis_backend_fd_add_client(channel));
    }

    // Falso se `done` nunca acontecer.
    template <class F>
    bool serve(F&& done) {
        const Micros end = clockNow() + kLimit;
        while (!done()) {
            if (clockNow() > end) return false;
            (void)dispatch(Millis{5});
        }
        return true;
    }
    // Trata tudo o que já foi mandado.
    void catchUp() {
        while (dispatch(Millis{0})) {
        }
    }
    // Quando as telas mudam, o KWin põe outro dispositivo no lugar e não solta os dedos do antigo.
    void changeScreens() {
        for (Client& client : clients_) {
            retire(client);
            client.device = createDevice(client.seat);
            announce(client.device);
        }
    }
    // Deixa o primeiro cliente sem dispositivo nenhum por um tempo.
    void retireFirst() { retire(clients_.front()); }
    void restoreFirst() {
        clients_.front().device = createDevice(clients_.front().seat);
        announce(clients_.front().device);
    }
    void place(const char* output, RectF area) {
        outputs[output] = area;
        changeScreens();
    }
    void remove(const char* output) {
        outputs.erase(output);
        changeScreens();
    }
    void disconnectFirst() { eis_client_disconnect(clients_.front().handle); }

    struct Landing {
        std::uint32_t finger = 0;
        PointF at;
    };
    // Cada tela de aparelho tem uma janela, com a barra de título no alto.
    std::map<std::string, RectF> outputs{
        {kMonitor, {0, 0, 1920, 1080}}, {kOutput, kScreen}, {kOther, {3200, 0, 1280, 800}}};
    std::vector<Landing> landings; // toques que chegaram a uma janela
    std::vector<Landing> moves;
    std::set<std::uint32_t> held; // dedos que as janelas ainda consideram encostados
    int clicks = 0;               // em uma barra de título
    int releases = 0;             // dedos que saíram de uma janela, como em um toque comum
    int answers = 0;              // pedidos de confirmação respondidos
    // As memórias do KWin: `m_activeTouchPoints`, `decorationPressId` e `m_gestureTaken`.
    std::set<std::uint32_t> touching;
    std::optional<std::uint32_t> gripping;
    bool gesture = false;
    // A janela tocada na barra passa a se mover com o que se mover, dedo ou mouse, nesta hora.
    std::optional<Micros> dragAt;
    bool dragging = false;
    std::optional<std::uint32_t> dragger; // o primeiro que se moveu, se foi um dedo
    bool bound = false;
    bool newestFirst = false; // a ordem em que ele lê os canais

  private:
    struct Client {
        eis_client* handle = nullptr;
        eis_seat* seat = nullptr;
        eis_device* device = nullptr;
        std::set<std::uint32_t> pressed; // `EisDevice::activeTouches`
    };

    eis_device* createDevice(eis_seat* seat) const {
        eis_device* const device = eis_seat_new_device(seat);
        eis_device_configure_capability(device, EIS_DEVICE_CAP_TOUCH);
        for (const auto& [name, place] : outputs) {
            eis_region* const region = eis_device_new_region(device);
            // Como no KWin, uma posição negativa dá a volta.
            eis_region_set_offset(region, static_cast<std::uint32_t>(static_cast<int>(place.x)),
                                  static_cast<std::uint32_t>(static_cast<int>(place.y)));
            eis_region_set_size(region, static_cast<std::uint32_t>(place.width),
                                static_cast<std::uint32_t>(place.height));
            eis_region_set_mapping_id(region, name.c_str());
            eis_region_add(region);
            eis_region_unref(region);
        }
        return device;
    }
    static void announce(eis_device* device) {
        eis_device_add(device);
        eis_device_resume(device);
    }
    void retire(Client& client) {
        eis_device_remove(client.device);
        eis_device_unref(std::exchange(client.device, nullptr));
        kinds_.erase(client.handle);
    }
    static void release(const Client& client) {
        if (client.device != nullptr) eis_device_unref(client.device);
        eis_seat_unref(client.seat);
    }

    bool dispatch(Millis patience) {
        std::vector<pollfd> set;
        set.reserve(channels_.size());
        for (eis* const channel : channels_) set.push_back({eis_get_fd(channel), POLLIN, 0});
        const bool any = poll(set.data(), set.size(), static_cast<int>(patience.count())) > 0;
        for (std::size_t i = 0; i < set.size(); ++i) {
            eis* const channel = channels_[newestFirst ? set.size() - 1 - i : i];
            eis_dispatch(channel);
            while (eis_event* const event = eis_get_event(channel)) {
                handle(event);
                eis_event_unref(event);
            }
        }
        // O laço do Qt só olha os temporizadores depois de tratar tudo o que chegou.
        if (dragAt && clockNow() >= *dragAt) {
            dragAt.reset();
            dragging = true;
        }
        return any;
    }
    void handle(eis_event* event) {
        eis_client* const handle = eis_event_get_client(event);
        const auto client = std::ranges::find(clients_, handle, &Client::handle);
        switch (eis_event_get_type(event)) {
        case EIS_EVENT_CLIENT_CONNECT: {
            EXPECT_TRUE(eis_client_is_sender(handle));
            eis_client_connect(handle);
            eis_seat* const seat = eis_client_new_seat(handle, "assento");
            eis_seat_configure_capability(seat, EIS_DEVICE_CAP_TOUCH);
            eis_seat_configure_capability(seat, EIS_DEVICE_CAP_KEYBOARD);
            eis_seat_add(seat);
            clients_.push_back({handle, seat, nullptr, {}});
            break;
        }
        case EIS_EVENT_SEAT_BIND:
            EXPECT_FALSE(eis_event_seat_has_capability(event, EIS_DEVICE_CAP_KEYBOARD));
            if (!eis_event_seat_has_capability(event, EIS_DEVICE_CAP_TOUCH)) break;
            client->device = createDevice(client->seat);
            announce(client->device);
            bound = true;
            break;
        case EIS_EVENT_CLIENT_DISCONNECT:
            if (!client->pressed.empty()) cancel();
            release(*client);
            clients_.erase(client);
            eis_client_disconnect(handle);
            break;
        case EIS_EVENT_TOUCH_DOWN:
            alone(event);
            client->pressed.insert(eis_event_touch_get_id(event));
            down(eis_event_touch_get_id(event),
                 {eis_event_touch_get_x(event), eis_event_touch_get_y(event)});
            break;
        case EIS_EVENT_TOUCH_MOTION:
            alone(event);
            if (!touching.contains(eis_event_touch_get_id(event))) break;
            if (dragging) {
                dragger = dragger.value_or(eis_event_touch_get_id(event));
                break;
            }
            moves.push_back({eis_event_touch_get_id(event),
                             {eis_event_touch_get_x(event), eis_event_touch_get_y(event)}});
            break;
        case EIS_EVENT_TOUCH_UP:
            alone(event);
            client->pressed.erase(eis_event_touch_get_id(event));
            if (eis_event_touch_get_is_cancel(event)) {
                cancel();
            } else {
                up(eis_event_touch_get_id(event));
            }
            break;
        case EIS_EVENT_FRAME: kinds_.erase(handle); break;
        case EIS_EVENT_SYNC: ++answers; break;
        default: break;
        }
    }
    // O protocolo proíbe misturar começo, movimento e fim em um mesmo quadro. A libeis de hoje não
    // confere, mas uma que conferisse derrubaria o canal.
    void alone(eis_event* event) {
        const auto [kind, first] =
            kinds_.try_emplace(eis_event_get_client(event), eis_event_get_type(event));
        EXPECT_TRUE(first || kind->second == eis_event_get_type(event));
    }

    void down(std::uint32_t finger, PointF at) {
        const auto output = std::ranges::find_if(outputs, [at](const auto& each) {
            const RectF& area = each.second;
            return at.x >= area.x && at.y >= area.y && at.x < area.x + area.width &&
                   at.y < area.y + area.height;
        });
        const bool inside = output != outputs.end() && output->first != kMonitor;
        touching.insert(finger);
        const Micros now = clockNow();
        // Só o primeiro dedo escolhe o que está sendo tocado.
        if (touching.size() == 1) {
            onTitle_ = inside && at.y < output->second.y + kTitleHeight;
            hurried_ = true;
        } else if (now - landing_ > kGesturePause) {
            hurried_ = false;
        }
        landing_ = now;
        if (gesture) return;
        if (touching.size() == 3 && hurried_) {
            gesture = true;
            held.clear();
            return;
        }
        if (dragging) return;
        if (held.empty()) {
            if (gripping) return;
            if (onTitle_) {
                gripping = finger;
                dragAt = now + kDragTime;
                return;
            }
        }
        if (!inside) return;
        landings.push_back({finger, at});
        EXPECT_TRUE(held.insert(finger).second) << "o KWin não espera isto e pode cair";
    }
    void up(std::uint32_t finger) {
        if (touching.erase(finger) == 0) return;
        if (gesture) {
            gesture = !touching.empty();
            return;
        }
        // O movimento de uma janela só acaba com o dedo que a move. A saída de outro para aqui.
        if (dragging && std::exchange(dragger, std::nullopt).value_or(finger) != finger) return;
        dragging = false;
        if (gripping == finger) {
            // Longe da barra, o KWin esquece o dedo, mas a janela ainda vai se mover.
            if (onTitle_) dragAt.reset();
            clicks += onTitle_ ? 1 : 0;
            gripping.reset();
        } else if (!onTitle_) {
            releases += static_cast<int>(held.erase(finger));
        }
        if (touching.empty()) onTitle_ = false;
    }
    void cancel() {
        if (touching.empty()) return;
        touching.clear();
        held.clear();
        gesture = false;
    }

    std::vector<eis*> channels_;
    std::vector<Client> clients_;
    std::map<eis_client*, eis_event_type> kinds_; // o que o quadro aberto de cada um já tem
    bool onTitle_ = false;
    Micros landing_{0};
    bool hurried_ = false;
};

class KwinTouchTest : public ::testing::Test {
  protected:
    std::unique_ptr<KwinTouch> connect(const char* output = kOutput) {
        auto touch = std::make_unique<KwinTouch>(kwin.connect(), output, fingers,
                                                 [this](bool value) { ready = value; });
        EXPECT_TRUE(kwin.serve([&] { return touch->region().has_value(); }));
        return touch;
    }
    // Encerrar espera pelo KWin, que aqui só anda dentro de `serve()`.
    void close(std::unique_ptr<KwinTouch>& touch) {
        std::atomic<bool> closed{false};
        std::thread closing([&] {
            touch.reset();
            closed = true;
        });
        EXPECT_TRUE(kwin.serve([&] { return closed.load(); }));
        closing.join();
    }
    // Espera a vez, como faz TouchReceiver.
    void press(KwinTouch& touch, std::uint8_t id, PointF at) {
        EXPECT_TRUE(kwin.serve([&] { return touch.ready(TouchPhase::Down); }));
        touch.down(id, at);
        touch.frame();
        kwin.catchUp();
    }
    void lift(KwinTouch& touch, std::uint8_t id) {
        touch.up(id);
        touch.frame();
        kwin.catchUp();
    }
    void cancel(KwinTouch& touch, std::uint8_t id) {
        touch.cancel(id);
        touch.frame();
        kwin.catchUp();
    }
    // Verdadeiro se um toque comum chega à janela e termina.
    bool tap(KwinTouch& touch) {
        const std::size_t before = kwin.landings.size();
        press(touch, 0, kWindow);
        const bool landed = kwin.landings.size() == before + 1;
        lift(touch, 0);
        return landed && kwin.held.empty() && kwin.touching.empty();
    }
    void wait(Millis time) {
        (void)kwin.serve([end = clockNow() + time] { return clockNow() > end; });
    }
    // Nada ficou à espera de um dedo.
    [[nodiscard]] bool forgotten() {
        return kwin.serve([this] {
            return kwin.touching.empty() && kwin.held.empty() && !kwin.gripping && !kwin.dragAt &&
                   !kwin.dragging;
        });
    }

    FakeKwin kwin;
    KwinFingers fingers;
    std::atomic<bool> ready{false};
};

TEST_F(KwinTouchTest, SoATelaDoAparelhoRecebeOToque) {
    for (const RectF area : {kScreen, RectF{-1280, -200, 1280, 800}}) {
        kwin.outputs[kOutput] = area;
        const auto touch = connect();
        press(*touch, 0, {0.25, 0.5});
        ASSERT_FALSE(kwin.landings.empty());
        EXPECT_NEAR(kwin.landings.back().at.x, area.x + 320, 1);
        EXPECT_NEAR(kwin.landings.back().at.y, area.y + 400, 1);
        touch->move(0, {0.5, 0.75});
        touch->frame();
        kwin.catchUp();
        ASSERT_FALSE(kwin.moves.empty());
        EXPECT_EQ(kwin.moves.back().finger, kwin.landings.back().finger);
        EXPECT_NEAR(kwin.moves.back().at.x, area.x + 640, 1);
        EXPECT_NEAR(kwin.moves.back().at.y, area.y + 600, 1);
        lift(*touch, 0);
    }
}

TEST_F(KwinTouchTest, SemARegiaoDaTelaNadaEMandado) {
    KwinTouch touch(kwin.connect(), "outra", fingers, [this](bool value) { ready = value; });
    ASSERT_TRUE(kwin.serve([&] { return kwin.bound; }));
    std::this_thread::sleep_for(Millis{50});
    press(touch, 0, kWindow);
    lift(touch, 0);
    EXPECT_FALSE(ready);
    EXPECT_TRUE(kwin.landings.empty());
}

TEST_F(KwinTouchTest, OsNumerosVoltamASerUsados) {
    const auto first = connect();
    const auto second = connect();
    for (KwinTouch* const touch : {first.get(), second.get(), first.get()}) {
        ASSERT_TRUE(tap(*touch));
        EXPECT_EQ(kwin.landings.back().finger, 10U) << "até 9 são da tela do próprio computador";
        EXPECT_TRUE(kwin.serve([this] {
            const std::uint32_t finger = fingers.take();
            fingers.give(finger);
            return finger == 10;
        }));
    }
}

TEST_F(KwinTouchTest, DedosAoMesmoTempoNuncaDividemUmNumero) {
    const auto first = connect();
    const auto second = connect();
    press(*first, 0, kWindow);
    press(*second, 0, kWindow);
    EXPECT_EQ(kwin.held.size(), 2U);
    lift(*first, 0);
    EXPECT_EQ(kwin.held.size(), 1U);
    lift(*second, 0);
    EXPECT_TRUE(forgotten());
}

TEST_F(KwinTouchTest, ABarraDeTituloContinuaClicavel) {
    const auto touch = connect();
    press(*touch, 0, kTitle);
    lift(*touch, 0);
    EXPECT_EQ(kwin.clicks, 1);
    EXPECT_TRUE(tap(*touch));
}

TEST_F(KwinTouchTest, DedoCanceladoNaBarraNaoPrendeOsProximosNemClica) {
    const auto touch = connect();
    press(*touch, 0, kTitle);
    ASSERT_TRUE(kwin.gripping);
    cancel(*touch, 0);
    EXPECT_TRUE(forgotten());
    EXPECT_EQ(kwin.clicks, 0);
    EXPECT_TRUE(tap(*touch));
}

// O segundo dedo se mexeu primeiro, e para o KWin é ele que leva a janela.
TEST_F(KwinTouchTest, UmaJanelaArrastadaComDoisDedosNaoPrendeABarra) {
    const auto touch = connect();
    press(*touch, 0, kTitle);
    ASSERT_TRUE(kwin.serve([this] { return kwin.dragging; }));
    press(*touch, 1, kWindow);
    touch->move(1, kTitle);
    touch->frame();
    kwin.catchUp();
    ASSERT_TRUE(kwin.dragger);
    cancel(*touch, 0);
    EXPECT_TRUE(forgotten());
    EXPECT_TRUE(tap(*touch));
}

TEST_F(KwinTouchTest, CancelarUmDedoValeParaTodosOsDoAparelho) {
    const auto touch = connect();
    press(*touch, 0, kTitle);
    press(*touch, 1, kWindow);
    cancel(*touch, 1);
    EXPECT_TRUE(forgotten());
    lift(*touch, 0); // este ainda estava no vidro
    EXPECT_EQ(kwin.clicks, 0);
    EXPECT_TRUE(tap(*touch));
}

TEST_F(KwinTouchTest, DepoisDeUmDedoPerdidoOProximoEsperaEmTodosOsAparelhos) {
    const auto first = connect();
    const auto second = connect();
    press(*first, 0, kTitle);
    EXPECT_TRUE(second->ready(TouchPhase::Down));
    cancel(*first, 0);
    for (const KwinTouch* const touch : {first.get(), second.get()}) {
        EXPECT_FALSE(touch->ready(TouchPhase::Down));
        EXPECT_TRUE(touch->ready(TouchPhase::Up));
    }
    EXPECT_TRUE(tap(*second));
    EXPECT_TRUE(forgotten());
}

TEST_F(KwinTouchTest, EncerrarComODedoNaBarraNaoDeixaNadaParaTras) {
    auto touch = connect();
    press(*touch, 0, kTitle);
    close(touch);
    EXPECT_TRUE(forgotten());
    EXPECT_EQ(kwin.clicks, 0);
    EXPECT_TRUE(fingers.takeLeft().empty());
}

TEST_F(KwinTouchTest, EncerrarLogoDepoisDeUmToqueNaoDaTrabalhoAOutros) {
    auto touch = connect();
    press(*touch, 0, kWindow);
    touch->up(0);
    touch->frame();
    close(touch);
    EXPECT_TRUE(forgotten());
    EXPECT_TRUE(fingers.takeLeft().empty());
}

// O agente fecha a captura antes do toque, e a saída pode sumir no meio da espera.
TEST_F(KwinTouchTest, EncerrarComATelaJaDesfeitaAindaSoltaABarra) {
    auto touch = connect();
    press(*touch, 0, kTitle);
    touch->hold(ScreenTouch::Change::Picture, true);
    kwin.catchUp();
    kwin.remove(kOutput);
    close(touch);
    EXPECT_TRUE(forgotten());
}

TEST_F(KwinTouchTest, ATelaQueSomeNaoTravaOsOutrosAparelhos) {
    const auto first = connect();
    const auto second = connect(kOther);
    press(*first, 0, kTitle);
    kwin.remove(kOutput);
    EXPECT_TRUE(forgotten());
    EXPECT_FALSE(first->region());
    EXPECT_TRUE(tap(*second));
}

// Outra tela cuida do que ficou, assim que o KWin voltar.
TEST_F(KwinTouchTest, EncerrarNaoEsperaParaSempreUmKwinCongelado) {
    auto first = connect();
    const auto second = connect(kOther);
    press(*first, 0, kTitle);
    const Micros start = clockNow();
    first.reset();
    EXPECT_LT(clockNow() - start, Millis{4'000});
    EXPECT_TRUE(kwin.gripping);
    EXPECT_TRUE(forgotten());
    EXPECT_TRUE(tap(*second));
}

TEST_F(KwinTouchTest, OCanalQueAcabaNoMeioDaEsperaDeixaORemedioParaOutro) {
    const auto first = connect();
    const auto second = connect(kOther);
    press(*first, 0, kTitle);
    cancel(*first, 0);
    kwin.disconnectFirst();
    EXPECT_TRUE(forgotten());
    EXPECT_TRUE(tap(*second));
}

// Com um dedo ainda encostado nele, o KWin cancela os de todos.
TEST_F(KwinTouchTest, OCanalQueAcabaNaoPrendeODedoDeOutro) {
    const auto first = connect();
    const auto second = connect(kOther);
    press(*second, 0, kTitle);
    press(*first, 0, kWindow);
    kwin.disconnectFirst();
    EXPECT_TRUE(forgotten());
    lift(*second, 0);
    EXPECT_TRUE(tap(*second));
}

// O dedo só é lido quando o KWin volta, muito depois de o outro aparelho ter recebido o número.
TEST_F(KwinTouchTest, OMeioSegundoDaJanelaContaDeQuandoOKwinLe) {
    auto first = connect();
    const auto second = connect(kOther);
    first->down(0, kTitle);
    first->frame();
    first.reset();
    std::this_thread::sleep_for(Millis{700});
    kwin.catchUp();
    EXPECT_TRUE(kwin.gripping);
    EXPECT_TRUE(forgotten());
    EXPECT_TRUE(tap(*second));
}

TEST_F(KwinTouchTest, SemDispositivoNenhumOsOutrosAparelhosNaoEsperam) {
    const auto first = connect();
    const auto second = connect(kOther);
    press(*first, 0, kWindow);
    cancel(*first, 0);
    kwin.retireFirst();
    press(*second, 0, kTitle);
    ASSERT_TRUE(kwin.gripping);
    // Quando ele volta, o remédio cancela também o dedo do outro.
    kwin.restoreFirst();
    EXPECT_TRUE(forgotten());
    lift(*second, 0);
    EXPECT_TRUE(tap(*second));
}

TEST_F(KwinTouchTest, DepoisDeUmaQuedaNenhumToqueSePerde) {
    // Um agente morto com o dedo na barra não se despede.
    KwinFingers inherited(10, 13);
    kwin.gripping = 11;
    kwin.dragging = true;
    KwinTouch touch(kwin.connect(), kOutput, inherited, [this](bool value) { ready = value; });
    ASSERT_TRUE(kwin.serve([this] { return ready.load(); }));
    EXPECT_TRUE(tap(touch));
}

TEST_F(KwinTouchTest, TelasMudandoNaoPrendemODedoEncostado) {
    const auto touch = connect();
    for (const PointF at : {kTitle, kWindow}) {
        press(*touch, 0, at);
        kwin.place(kOutput, {0, 1080, 1280, 800});
        EXPECT_TRUE(forgotten());
        lift(*touch, 0);
        EXPECT_EQ(kwin.clicks, 0);
        EXPECT_TRUE(tap(*touch));
        EXPECT_GE(kwin.landings.back().at.y, 1080);
    }
}

// O KWin chega a trocar o dispositivo várias vezes na mesma mudança. O que foi mandado ao que já saiu
// se perde calado.
TEST_F(KwinTouchTest, OFimQueCruzaComATrocaDeDispositivoEMostradoDeNovo) {
    const auto touch = connect();
    for (const PointF at : {kTitle, kWindow}) {
        press(*touch, 0, at);
        touch->up(0);
        touch->frame();
        std::this_thread::sleep_for(Millis{20});
        for (int i = 0; i < 3; ++i) kwin.changeScreens();
        EXPECT_TRUE(forgotten());
        EXPECT_TRUE(tap(*touch));
    }
}

TEST_F(KwinTouchTest, APerguntaQueSePerdeEFeitaDeNovo) {
    const auto touch = connect();
    press(*touch, 0, kTitle);
    cancel(*touch, 0);
    std::this_thread::sleep_for(Millis{650});
    kwin.changeScreens();
    EXPECT_TRUE(forgotten());
    EXPECT_TRUE(tap(*touch));
}

TEST_F(KwinTouchTest, ORemedioQueSePerdeTambemEMostradoDeNovo) {
    const auto touch = connect();
    press(*touch, 0, kTitle);
    cancel(*touch, 0);
    // Congelado a cada volta depois da pergunta que antecede o remédio, ele não o lê. Da segunda volta
    // em diante, responde antes ao pedido que veio com o remédio perdido.
    for (const int expected : {1, 2, 2}) {
        const int answers = kwin.answers + expected;
        ASSERT_TRUE(kwin.serve([&] { return kwin.answers >= answers; }));
        std::this_thread::sleep_for(Millis{50});
        EXPECT_FALSE(touch->ready(TouchPhase::Down)) << "o remédio ainda não foi lido";
        kwin.changeScreens();
        EXPECT_TRUE(kwin.gripping);
    }
    EXPECT_TRUE(forgotten());
    EXPECT_TRUE(tap(*touch));
}

// Parado, ele lê de uma vez o dedo, o cancelamento e o que vier depois, e só então conta o meio
// segundo da janela.
TEST_F(KwinTouchTest, KwinAtrasadoNaoDeixaAJanelaSeMoverSozinha) {
    const auto touch = connect();
    touch->down(0, kTitle);
    touch->frame();
    touch->cancel(0);
    touch->frame();
    std::this_thread::sleep_for(Millis{700});
    kwin.catchUp();
    EXPECT_TRUE(forgotten());
    EXPECT_TRUE(tap(*touch));

    // Parado depois de ler, até a hora do remédio: ele trata a mensagem antes do temporizador vencido.
    press(*touch, 0, kTitle);
    cancel(*touch, 0);
    std::this_thread::sleep_for(Millis{700});
    kwin.catchUp();
    EXPECT_TRUE(forgotten());
    EXPECT_TRUE(tap(*touch));
}

// Cada aparelho tem o próprio canal, e nada garante a ordem entre dois.
TEST_F(KwinTouchTest, UmNumeroSoMudaDeAparelhoDepoisDeOKwinLerOFimDele) {
    const auto first = connect();
    const auto second = connect(kOther);
    press(*first, 0, kWindow);
    first->up(0);
    first->frame();
    second->down(0, kWindow);
    second->frame();
    kwin.catchUp();
    ASSERT_EQ(kwin.landings.size(), 2U);
    EXPECT_NE(kwin.landings[0].finger, kwin.landings[1].finger);
    lift(*second, 0);
    EXPECT_TRUE(forgotten());
}

TEST_F(KwinTouchTest, OCancelamentoLidoAntesDoFimDeOutroAparelhoNaoPrendeABarra) {
    const auto first = connect();
    const auto second = connect(kOther);
    press(*second, 0, kTitle);
    press(*first, 0, kWindow);
    second->up(0);
    second->frame();
    first->cancel(0);
    first->frame();
    kwin.catchUp();
    EXPECT_TRUE(forgotten());
    EXPECT_TRUE(tap(*first));
    EXPECT_TRUE(tap(*second));
}

// Meio segundo parado em uma janela já seria um toque longo.
TEST_F(KwinTouchTest, ODedoLidoDepoisDoCancelamentoDeOutroAparelhoSaiLogo) {
    const auto first = connect();
    const auto second = connect(kOther);
    press(*first, 0, kWindow);
    second->down(0, kWindow);
    second->frame();
    first->cancel(0);
    first->frame();
    const Micros start = clockNow();
    EXPECT_TRUE(kwin.serve([this] { return kwin.landings.size() == 2 && kwin.touching.empty(); }));
    EXPECT_LT(clockNow() - start, Millis{300});
    lift(*second, 0);
    EXPECT_TRUE(forgotten());
    EXPECT_TRUE(tap(*second));
}

TEST_F(KwinTouchTest, CancelarEmUmAparelhoNaoViraCliqueNoOutro) {
    const auto first = connect();
    const auto second = connect(kOther);
    kwin.newestFirst = true;
    for (const PointF at : {kWindow, kTitle}) {
        press(*second, 0, at);
        press(*first, 0, kWindow);
        first->cancel(0);
        std::this_thread::sleep_for(Millis{20}); // o outro já soube, e o KWin ainda não
        first->frame();
        kwin.catchUp();
        EXPECT_TRUE(forgotten());
        lift(*second, 0);
        EXPECT_EQ(kwin.releases, 0);
        EXPECT_EQ(kwin.clicks, 0);
        EXPECT_TRUE(tap(*second));
        kwin.releases = 0;
    }
}

TEST_F(KwinTouchTest, ODedoCanceladoPorOutroAparelhoNaoPrecisaSairDoVidro) {
    const auto first = connect();
    const auto second = connect(kOther);
    press(*second, 0, kTitle);
    press(*first, 0, kWindow);
    cancel(*first, 0);
    EXPECT_TRUE(forgotten());
    EXPECT_TRUE(tap(*first));
    lift(*second, 0);
    EXPECT_TRUE(tap(*second));
}

// Entre perguntar se pode encostar e encostar, outro aparelho pode cancelar.
TEST_F(KwinTouchTest, QuemPerdeuAVezNaoEncosta) {
    const auto first = connect();
    const auto second = connect(kOther);
    press(*first, 0, kWindow);
    ASSERT_TRUE(second->ready(TouchPhase::Down));
    first->cancel(0);
    second->down(0, kTitle);
    second->frame();
    first->frame();
    kwin.catchUp();
    EXPECT_FALSE(kwin.gripping);
    EXPECT_TRUE(forgotten());
    second->up(0);
    second->frame();
    EXPECT_TRUE(tap(*second));
}

TEST_F(KwinTouchTest, GestoDoKwinNaoPrendeABarra) {
    const auto touch = connect();
    press(*touch, 0, kTitle);
    press(*touch, 1, kWindow);
    press(*touch, 2, kWindow);
    ASSERT_TRUE(kwin.gesture);
    lift(*touch, 0);
    lift(*touch, 1);
    // Até o último sair, o KWin não ouve nada.
    wait(Millis{700});
    lift(*touch, 2);
    EXPECT_TRUE(forgotten());
    EXPECT_EQ(kwin.clicks, 0);
    EXPECT_TRUE(tap(*touch));
}

TEST_F(KwinTouchTest, VariosDedosSemPressaNaoFazemNinguemEsperar) {
    const auto touch = connect();
    for (std::uint8_t id = 0; id < 4; ++id) {
        press(*touch, id, kWindow);
        std::this_thread::sleep_for(Millis{310});
    }
    EXPECT_EQ(kwin.held.size(), 4U);
    lift(*touch, 2);
    EXPECT_TRUE(touch->ready(TouchPhase::Down));
    press(*touch, 2, kWindow);
    for (std::uint8_t id = 0; id < 4; ++id) lift(*touch, id);
    EXPECT_EQ(kwin.landings.size(), 5U);
    EXPECT_TRUE(forgotten());
    wait(Millis{50});
    EXPECT_TRUE(touch->ready(TouchPhase::Down));
}

TEST_F(KwinTouchTest, DoisDedosJuntosNaoFazemNinguemEsperar) {
    const auto touch = connect();
    press(*touch, 0, kWindow);
    press(*touch, 1, kWindow);
    lift(*touch, 0);
    lift(*touch, 1);
    EXPECT_TRUE(forgotten());
    wait(Millis{50});
    EXPECT_TRUE(touch->ready(TouchPhase::Down));
}

TEST_F(KwinTouchTest, CancelarEmUmAparelhoNaoPrendeODedoDoOutro) {
    const auto first = connect();
    const auto second = connect();
    press(*first, 0, kTitle);
    press(*second, 0, kWindow);
    cancel(*second, 0);
    lift(*first, 0);
    EXPECT_TRUE(forgotten());
    EXPECT_TRUE(tap(*second));
    EXPECT_TRUE(tap(*first));
}

TEST_F(KwinTouchTest, ODedoJaCanceladoNaoLevaJuntoOQueVeioDepois) {
    const auto first = connect();
    const auto second = connect();
    press(*first, 0, kWindow);
    press(*second, 0, kWindow);
    cancel(*first, 0); // o KWin cancela os dois
    EXPECT_TRUE(kwin.held.empty());
    press(*first, 0, kWindow);
    second->move(0, kTitle);
    cancel(*second, 0);
    EXPECT_EQ(kwin.held.size(), 1U);
    lift(*first, 0);
    EXPECT_TRUE(forgotten());
    EXPECT_TRUE(tap(*second));
}

TEST_F(KwinTouchTest, SoltaOQueAVersaoAnteriorPrendeu) {
    KwinFingers inherited(1, 2'000);
    kwin.gripping = 637;
    kwin.dragging = true;
    KwinTouch touch(kwin.connect(), kOutput, inherited, [](bool) {});
    EXPECT_TRUE(forgotten());
    kwin.catchUp();
    EXPECT_EQ(kwin.clicks, 0);
    EXPECT_TRUE(tap(touch));
}

TEST_F(KwinTouchTest, EnquantoATelaMudaNenhumDedoEncosta) {
    using Change = ScreenTouch::Change;
    const auto touch = connect();
    press(*touch, 0, kWindow);
    touch->hold(Change::Placement, true);
    kwin.catchUp();
    EXPECT_TRUE(forgotten());
    touch->hold(Change::Picture, true);
    touch->hold(Change::Placement, false);
    EXPECT_FALSE(tap(*touch));
    touch->hold(Change::Picture, false);
    EXPECT_TRUE(tap(*touch));
}

TEST_F(KwinTouchTest, KwinCongeladoNaoPerdeOFimDoToque) {
    const auto touch = connect();
    touch->down(0, kWindow);
    touch->frame();
    for (int i = 0; i < 20'000; ++i) {
        touch->move(0, {0.25 + i / 40'000.0, 0.5});
        touch->frame();
    }
    touch->up(0);
    touch->frame();
    EXPECT_TRUE(kwin.serve([&] { return kwin.landings.size() == 1; }));
    EXPECT_TRUE(forgotten());
    EXPECT_LT(kwin.moves.size(), 20'000U) << "a espera não pode crescer sem limite";
    EXPECT_TRUE(tap(*touch));
}

TEST_F(KwinTouchTest, CanalEncerradoPeloKwinEAvisado) {
    const auto touch = connect();
    ASSERT_TRUE(kwin.serve([&] { return ready.load(); }));
    press(*touch, 0, kWindow);
    kwin.disconnectFirst();
    EXPECT_TRUE(kwin.serve([&] { return !ready; }));
    EXPECT_FALSE(touch->region());
    lift(*touch, 0);
    press(*touch, 0, kWindow);
    EXPECT_EQ(kwin.landings.size(), 1U);
}

TEST(EiChannelKwinTest, SoConfirmaOQueJaFoiEntregueESemOKwinNaoHaRegiao) {
    FakeKwin kwin;
    EiChannel channel(kwin.connect(), kOutput);
    ASSERT_TRUE(
        kwin.serve([&] { return channel.receive() && channel.send() && channel.region(); }));
    channel.down(10, {2000, 400});
    const std::uint64_t receipt = channel.ask();
    channel.send();
    kwin.catchUp();
    EXPECT_EQ(kwin.landings.size(), 1U);
    EXPECT_LT(channel.answered(), receipt);
    EXPECT_TRUE(channel.receive());
    EXPECT_EQ(channel.answered(), receipt);

    EXPECT_EQ(::shutdown(channel.descriptor(), SHUT_RDWR), 0);
    EXPECT_FALSE(channel.receive());
    EXPECT_FALSE(channel.region());
}

// Um canal cru, para o que a biblioteca do servidor nunca mandaria.
class EiChannelTest : public ::testing::Test {
  protected:
    EiChannelTest() {
        std::array<int, 2> ends{};
        EXPECT_EQ(::socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, ends.data()), 0);
        other = UniqueFd(ends[0]);
        channel.emplace(UniqueFd(ends[1]), kOutput);
    }
    void write(const std::vector<std::uint32_t>& words) const {
        const std::size_t size = words.size() * sizeof(std::uint32_t);
        EXPECT_EQ(::send(other.get(), words.data(), size, MSG_NOSIGNAL),
                  static_cast<ssize_t>(size));
    }
    [[nodiscard]] bool answered() const {
        std::array<char, 64> data{};
        return ::recv(other.get(), data.data(), data.size(), MSG_DONTWAIT) > 0;
    }

    UniqueFd other;
    std::optional<EiChannel> channel;
};

TEST_F(EiChannelTest, MensagemEmPedacosEsperaOResto) {
    write({0, 0, 20});
    EXPECT_TRUE(channel->receive());
    channel->send();
    EXPECT_FALSE(answered());
    write({0, 1});
    EXPECT_TRUE(channel->receive());
    channel->send();
    EXPECT_TRUE(answered());
}

TEST_F(EiChannelTest, TamanhoImpossivelEncerraOCanal) {
    write({0, 0, 8, 0});
    EXPECT_FALSE(channel->receive());
}

TEST_F(EiChannelTest, TamanhoEnormeEncerraOCanal) {
    write({0, 0, 0x7fffffff, 0});
    EXPECT_FALSE(channel->receive());
}

TEST_F(EiChannelTest, ArgumentoFaltandoEncerraOCanal) {
    write({0, 0, 20, 2, 1}); // a conexão sem o número dela
    EXPECT_FALSE(channel->receive());
}

TEST_F(EiChannelTest, TextoMaiorQueAMensagemEncerraOCanal) {
    write({0, 0, 32, 2, 1, 7, 0, 1}); // a conexão é o objeto 7
    write({7, 0, 28, 1, 8, 0, 1});    // o assento é o 8
    write({8, 0, 28, 2, 1, 0, 0xffffffff});
    EXPECT_FALSE(channel->receive());
}

} // namespace
