// Interface real, com cliques reais, diante de um agente simulado que registra os pedidos.
#include <QClipboard>
#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQmlExtensionPlugin>
#include <QQuickItem>
#include <QQuickWindow>
#include <QTemporaryDir>
#include <QTest>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

#include "agent_client.hpp"
#include "md/agent/ipc.hpp"

#ifdef Q_OS_WIN
// A comparação de um json passa pelos tipos que o Qt só anuncia nos cabeçalhos dele.
#include <qt_windows.h>
#endif

using nlohmann::json;

// O módulo QML é estático e precisa ser puxado para o binário.
Q_IMPORT_QML_PLUGIN(MultiDisplayPlugin)

namespace {

std::string tabletKey() {
    return std::string(64, 'a');
}
std::string phoneKey() {
    return std::string(64, 'b');
}

json size(int width, int height) {
    return {{"width", width}, {"height", height}};
}

// Estado de um computador sem aparelho, como o agente o descreve.
json idleState() {
    return {{"version", MD_VERSION},
            {"system", "linux"},
            {"sessions", json::array()},
            {"devices", json::array()},
            {"pairing",
             {{"open", false},
              {"uri", ""},
              {"secondsLeft", 0},
              {"asking", false},
              {"name", ""},
              {"code", ""}}},
            {"reason", "none"},
            {"settings",
             {{"displayName", "MultiDisplay-ab12"},
              {"touchWithScreen", true},
              {"startScreen", true},
              {"rememberScreen", false},
              {"maxShortSide", 1200},
              {"networkInterface", ""},
              {"usbAutomatic", false}}},
            {"interfaces",
             {{{"name", "enp6s0"}, {"address", "192.168.0.10"}, {"wireless", false}},
              {{"name", "wlp3s0"}, {"address", "192.168.0.27"}, {"wireless", true}}}},
            {"address", ""},
            {"announced", false},
            {"usb", true},
            {"locked", false},
            {"ephemeral", false},
            {"placement", true}};
}

// Uma linha da lista de aparelhos. Sem impressão digital, só o cabo conhece o aparelho.
json device(const std::string& key, const std::string& name, const std::string& status,
            const std::string& port = "") {
    const bool paired = !key.starts_with("usb:");
    return {{"key", key},
            {"port", port},
            {"name", name},
            {"number", paired ? 1 : 0},
            {"status", status},
            {"reason", "none"},
            {"nearby", false},
            {"paired", paired},
            {"pairedAt", paired ? 1'766'000'000 : 0},
            {"touchAllowed", false}};
}

json session(int number, const std::string& key, const std::string& name, const std::string& output,
             const json& screen) {
    const std::string suffix = number > 1 ? " " + std::to_string(number) : "";
    json features;
    for (const char* feature : {"screen", "touch", "playback", "microphone", "camera"}) {
        const bool on = feature == std::string("screen") || feature == std::string("playback");
        features[feature] = {{"state", on ? "on" : "off"}, {"reason", "none"}, {"wanted", on}};
    }
    return {{"number", number},
            {"phase", "connected"},
            {"route", "usb"},
            {"reason", "none"},
            {"device",
             {{"name", name},
              {"id", key},
              {"panel", screen},
              {"frontCamera", true},
              {"backCamera", true},
              {"microphone", true},
              {"touches", 10}}},
            {"names",
             {{"speakers", "MultiDisplay Speakers" + suffix},
              {"microphone", "MultiDisplay Microphone" + suffix},
              {"camera", "MultiDisplay Camera" + suffix},
              {"cameraNode", number > 1 ? "multidisplay.camera." + std::to_string(number)
                                        : "multidisplay.camera"},
              {"screen", "multidisplay:" + std::to_string(number)}}},
            {"features", features},
            {"approvals", json::array()},
            {"screenPhase", "open"},
            {"touchGranted", false},
            {"screen", screen},
            {"screenOutput", output},
            {"misplaced", false},
            {"mirrored", false},
            {"quality",
             {{"level", 0},
              {"video", screen},
              {"fps", 60},
              {"bitrate", 20'000'000},
              {"cause", "none"}}},
            {"camera", {{"front", true}, {"video", size(0, 0)}, {"fps", 30}, {"maxHeight", 720}}},
            {"preferences",
             {{"profile", "automatic"},
              {"orientation", "automatic"},
              {"side", "right"},
              {"align", "start"},
              {"shift", 0},
              {"neighbor", number > 1 ? "multidisplay:1" : "DP-2"},
              {"scale", 1.25}}},
            {"metrics", json::object()},
            {"cameraReachesAll", true}};
}

json connectedState() {
    json state = idleState();
    state["sessions"] = {
        session(1, tabletKey(), "Galaxy Tab da sala", "Virtual-MultiDisplay", size(1920, 1200))};
    state["devices"] = {device(tabletKey(), "Galaxy Tab da sala", "connected", "usb:1")};
    return state;
}

// O tablet pelo cabo e o celular pela rede, cada um com a sua tela.
json twoConnectedState() {
    json state = connectedState();
    json phone = session(2, phoneKey(), "Celular", "Virtual-MultiDisplay-1", size(1080, 1920));
    phone["route"] = "lan";
    state["sessions"].push_back(phone);
    json row = device(phoneKey(), "Celular", "connected");
    row["nearby"] = true;
    state["devices"].push_back(row);
    return state;
}

} // namespace

class UiTest final : public QObject {
    Q_OBJECT

  private:
    static constexpr const char* kScreen = "tela-multidisplay:1";
    static constexpr const char* kPhoneScreen = "tela-multidisplay:2";

    QTemporaryDir directory_;
    const QString launched_ =
        directory_.filePath("iniciado"); // aparece quando a janela inicia um agente
    std::unique_ptr<md::ipc::Server> server_;
    std::mutex mutex_;
    json state_ = idleState();
    std::vector<json> requests_;
    std::unique_ptr<QQmlApplicationEngine> engine_;
    QQuickWindow* window_ = nullptr;
    QStringList warnings_;
    std::atomic<bool> stuck_{false}; // o agente recebe o diagnóstico e não responde
    std::atomic<int> frames_{0};     // imagens que a janela já desenhou
    int shown_ = 0;
    std::ptrdiff_t marks_ = 0;

    [[nodiscard]] bool openServer() {
        server_ = md::ipc::Server::open(
            [this](md::ipc::Server::ClientId client, const std::string& message) {
                const json request = json::parse(message);
                json result;
                {
                    const std::lock_guard lock(mutex_);
                    requests_.push_back(request);
                    if (request["command"] == "subscribe") result = state_;
                }
                if (request["command"] == "subscribe") server_->subscribe(client);
                if (request["command"] == "diagnose") {
                    if (stuck_) return;
                    result = {{{"id", "screen"},
                               {"title", "Segunda tela"},
                               {"result", "ok"},
                               {"detail", "KDE com tela virtual."},
                               {"fix", ""}},
                              {{"id", "usb"},
                               {"title", "Cabo USB"},
                               {"result", "missing"},
                               {"detail", "Falta a regra de acesso."},
                               {"fix", "Instale o pacote do sistema."}}};
                }
                if (request["command"] == "metrics") result = {{"device", request["device"]}};
                server_->send(client,
                              json{{"id", request["id"]}, {"ok", true}, {"result", result}}.dump());
            });
        return server_ != nullptr;
    }
    [[nodiscard]] AgentClient* agent() const {
        return engine_->singletonInstance<AgentClient*>("MultiDisplay", "Agent");
    }
    void send(const json& state) {
        {
            const std::lock_guard lock(mutex_);
            state_ = state;
        }
        server_->broadcast(json{{"event", "state"}, {"state", state}}.dump());
    }
    void show(json state) {
        state["ensaio"] = ++shown_;
        send(state);
        QVERIFY(QTest::qWaitFor(
            [&] { return agent()->state().value(QStringLiteral("ensaio")).toInt() == shown_; }));
        settle();
    }
    // Até o agente simulado receber os pedidos e o desenho parar. Conta imagens, e não tempo: em um
    // computador ocupado, um prazo fixo acabaria no meio do caminho.
    void settle() {
        agent()->call(QStringLiteral("ensaio"));
        ++marks_;
        QVERIFY(QTest::qWaitFor([&] { return count("ensaio") == marks_; }));
        for (int round = 0; round < 100; ++round) {
            const QList<QRectF> before = places();
            const int next = frames_ + 3;
            QVERIFY(QTest::qWaitFor([&] {
                window_->update();
                return frames_ >= next;
            }));
            if (places() == before) return;
        }
        QFAIL("O desenho não para.");
    }
    // Guarda a imagem para revisão visual quando MD_UI_SHOTS indica uma pasta.
    void shot(const char* name) {
        const QString folder = qEnvironmentVariable("MD_UI_SHOTS");
        if (!folder.isEmpty()) window_->grabWindow().save(folder + "/" + name + ".png");
    }
    // Tudo o que está à vista, inclusive em janelas sobrepostas, que ficam fora da árvore da raiz.
    [[nodiscard]] QList<QQuickItem*> visibleItems() const {
        QQuickItem* content = window_->contentItem();
        QList<QQuickItem*> items{content->parentItem() != nullptr ? content->parentItem()
                                                                  : content};
        for (qsizetype i = 0; i < items.size(); ++i) {
            for (QQuickItem* child : items[i]->childItems()) {
                if (child->isVisible()) items << child;
            }
        }
        return items;
    }
    [[nodiscard]] QList<QRectF> places() const {
        QList<QRectF> places;
        for (const QQuickItem* candidate : visibleItems())
            places << candidate->mapRectToScene(candidate->boundingRect());
        return places;
    }
    [[nodiscard]] QQuickItem* item(const char* name) const {
        for (QQuickItem* candidate : visibleItems()) {
            if (candidate->objectName() == QLatin1String(name)) return candidate;
        }
        return nullptr;
    }
    [[nodiscard]] bool sees(const char* text) const {
        return std::ranges::any_of(visibleItems(), [&](const QQuickItem* candidate) {
            return candidate->property("text").toString().contains(QString::fromUtf8(text));
        });
    }
    // Uma opção cortada pela borda está na árvore, mas ninguém consegue lê-la.
    [[nodiscard]] bool fits(const char* name) const {
        const QQuickItem* target = item(name);
        return target != nullptr && window_->contentItem()->boundingRect().contains(
                                        target->mapRectToScene(target->boundingRect()));
    }
    // Como a pessoa, rola a coluna até o que está fora da vista.
    void reveal(const QQuickItem* target) {
        for (QQuickItem* each = target->parentItem(); each != nullptr; each = each->parentItem()) {
            if (!each->inherits("QQuickFlickable")) continue;
            const QRectF area = target->mapRectToItem(each, target->boundingRect());
            const double beyond =
                std::max(0.0, area.bottom() - each->height()) + std::min(0.0, area.top());
            if (beyond == 0) continue;
            each->setProperty("contentY", each->property("contentY").toDouble() + beyond);
            settle();
        }
    }
    void click(const char* name) {
        QTRY_VERIFY2(item("guarda") == nullptr, name); // o que acabou de mudar segura os cliques
        QQuickItem* target = item(name);
        QVERIFY2(target != nullptr, name);
        reveal(target);
        const QPointF center = target->mapToScene({target->width() / 2, target->height() / 2});
        QTest::mouseClick(window_, Qt::LeftButton, {}, center.toPoint());
        settle();
    }
    [[nodiscard]] std::ptrdiff_t count(const char* command) {
        const std::lock_guard lock(mutex_);
        return std::ranges::count_if(
            requests_, [&](const json& request) { return request["command"] == command; });
    }
    [[nodiscard]] json last(const char* command) {
        const std::lock_guard lock(mutex_);
        for (auto it = requests_.rbegin(); it != requests_.rend(); ++it) {
            if ((*it)["command"] == command) return *it;
        }
        return nullptr;
    }
    // Uma tela como o sistema a descreve para a janela.
    static QVariantMap screen(const char* name, QRectF area, const char* model = "") {
        return {{"name", name},         {"model", model},        {"virtualX", area.x()},
                {"virtualY", area.y()}, {"width", area.width()}, {"height", area.height()}};
    }
    void placeScreens(QRectF ours) {
        item("mesa")->setProperty("screens", QVariantList{screen("DP-2", {0, 0, 3440, 1440}),
                                                          screen("Virtual-MultiDisplay", ours)});
        settle();
    }
    void placeBoth(QRectF tablet, QRectF phone) {
        item("mesa")->setProperty("screens", QVariantList{screen("DP-2", {0, 0, 3440, 1440}),
                                                          screen("Virtual-MultiDisplay", tablet),
                                                          screen("Virtual-MultiDisplay-1", phone)});
        settle();
    }
    // Um aparelho recém-conectado, sem nada do ensaio anterior.
    void connectAt(QRectF ours) {
        show(idleState());
        show(connectedState());
        placeScreens(ours);
    }
    [[nodiscard]] QRectF scene(const char* name) const {
        const QQuickItem* target = item(name);
        return target != nullptr ? target->mapRectToScene(target->boundingRect()) : QRectF();
    }
    // De quem é o painel aberto, quando há mais de um aparelho conectado.
    [[nodiscard]] QString titled() const {
        const QQuickItem* title = item("titulo-do-painel");
        return title != nullptr ? title->property("text").toString() : QString();
    }
    [[nodiscard]] QString noticed() const {
        const QQuickItem* notice = item("aviso-da-mesa");
        return notice != nullptr ? notice->property("text").toString() : QString();
    }
    // Arrasta a tela do aparelho até um ponto da área de trabalho, como a pessoa faria: sem parar.
    void drag(QPointF target, const std::function<void()>& underway, int steps = 20,
              const char* tablet = kScreen) {
        const double ratio = item("mesa")->property("ratio").toDouble();
        const QRectF ours = scene(tablet);
        const QPointF origin = scene("monitor-DP-2").isValid() ? scene("monitor-DP-2").topLeft()
                                                               : scene("monitor-DP-1").topLeft();
        const QPointF start = ours.center();
        const QPointF end = start + origin + target * ratio - ours.topLeft();
        QTest::mousePress(window_, Qt::LeftButton, {}, start.toPoint());
        for (int i = 1; i <= steps; ++i) {
            QTest::mouseMove(window_, (start + (end - start) * i / steps).toPoint());
            QTest::qWait(10);
            if (i % 5 != 0) continue;
            settle(); // até a tela terminar de correr até o encaixe
            underway();
        }
        shot("07-arraste");
        QTest::mouseRelease(window_, Qt::LeftButton, {}, end.toPoint());
        settle();
    }
    void openTab(int number) {
        window_->findChild<QObject*>("abas")->setProperty("currentIndex", number);
        settle();
    }

  private slots:
    void initTestCase() {
        qputenv("XDG_RUNTIME_DIR", directory_.path().toLocal8Bit());
        // Quando o canal some, a janela inicia um agente: aqui, o que só deixa um sinal.
        qputenv("MD_ENSAIO_AGENTE", launched_.toLocal8Bit());
        const QString folder = QCoreApplication::applicationDirPath() + "/agente";
        qputenv("PATH", QDir::toNativeSeparators(folder).toLocal8Bit() +
                            QDir::listSeparator().toLatin1() + qgetenv("PATH"));
        QVERIFY(openServer());
        engine_ = std::make_unique<QQmlApplicationEngine>();
        connect(engine_.get(), &QQmlEngine::warnings, this, [this](const QList<QQmlError>& list) {
            for (const QQmlError& error : list) warnings_ << error.toString();
        });
        engine_->loadFromModule("MultiDisplay", "Main");
        QVERIFY(!engine_->rootObjects().isEmpty());
        window_ = qobject_cast<QQuickWindow*>(engine_->rootObjects().constFirst());
        connect(
            window_, &QQuickWindow::frameSwapped, this, [this] { ++frames_; },
            Qt::DirectConnection);
        QTRY_VERIFY(agent()->ready());
        settle();
    }

    // Um erro de vínculo em qualquer tela reprova o ensaio que o provocou.
    void cleanup() {
        const QStringList found = std::exchange(warnings_, {});
        QVERIFY2(found.isEmpty(), qPrintable(found.join('\n')));
    }

    void semAparelhoOfereceOsDoisCaminhos() {
        shot("01-inicio");
        QVERIFY(sees("Ligue um aparelho Android com um cabo de dados"));
        QVERIFY(item("parar") == nullptr);
        click("conectar-wifi");
        QVERIFY(last("open_pairing").is_null()); // antes é preciso escolher a rede
        shot("02-escolher-rede");
        // Computador com cabo e Wi-Fi: as duas redes não cabem na mesma linha.
        QVERIFY(fits("opcao-enp6s0"));
        QVERIFY(fits("opcao-wlp3s0"));
        click("opcao-wlp3s0");
        QCOMPARE(last("set_settings")["networkInterface"], "wlp3s0");
        QTRY_VERIFY(!last("open_pairing").is_null());
        click("conectar-wifi"); // de novo, desiste
        QVERIFY(item("opcao-wlp3s0") == nullptr);
    }

    void pareamentoMostraQrEPedeConfirmacao() {
        json state = idleState();
        state["address"] = "192.168.0.27:47800";
        state["pairing"]["open"] = true;
        state["pairing"]["secondsLeft"] = 52;
        state["pairing"]["uri"] =
            "multidisplay://pair?v=1&h=192.168.0.27:47800&t=" + std::string(32, '7') +
            "&f=" + std::string(64, 'c');
        show(state);
        QVERIFY(item("qr") != nullptr);
        shot("03-qr");
        state["pairing"]["asking"] = true;
        state["pairing"]["name"] = "Galaxy Tab";
        state["pairing"]["code"] = "482913";
        show(state);
        shot("04-conferencia");
        click("parear");
        QCOMPARE(last("answer_pairing")["accepted"], true);
        state = idleState();
        state["reason"] = "permission_denied";
        show(state);
        QVERIFY(sees("O pareamento foi recusado no aparelho."));
        // De um aparelho conhecido, o motivo fica na linha dele, mesmo depois que ele some.
        state = idleState();
        state["devices"] = {device(tabletKey(), "Galaxy Tab da sala", "absent")};
        show(state);
        QVERIFY(!sees("Galaxy Tab da sala"));
        state["devices"][0]["reason"] = "background";
        show(state);
        QVERIFY(sees("Galaxy Tab da sala") && sees("Abra-o de novo para continuar."));
        show(idleState());
    }

    void sessaoLigaEDesligaFuncoes() {
        json state = connectedState();
        show(state);
        shot("05-sessao");
        click("chave-touch");
        QCOMPARE(last("set_feature")["feature"], "touch");
        QCOMPARE(last("set_feature")["device"], tabletKey());
        QCOMPARE(last("set_feature")["on"], true);
        // A chave só muda quando o agente confirma.
        QCOMPARE(item("chave-touch")->property("on").toBool(), false);
        for (const char* name : {"touch", "microphone"})
            state["sessions"][0]["features"][name].update({{"state", "on"}, {"wanted", true}});
        state["sessions"][0]["features"]["camera"]["reason"] = "permission_denied";
        state["sessions"][0]["approvals"] = {"touch"};
        state["sessions"][0]["quality"]["level"] = 2;
        state["sessions"][0]["quality"]["cause"] = "congestion";
        show(state);
        shot("06-compartilhando");
        QCOMPARE(item("chave-touch")->property("on").toBool(), true);
        QVERIFY(sees("Conectado pelo cabo. Em uso: toque, microfone."));
        click("permitir");
        QCOMPARE(last("answer_approval")["approved"], true);
        QCOMPARE(last("answer_approval")["device"], tabletKey());
        click("parar");
        QVERIFY(!last("stop_sharing").is_null());
    }

    // Com a lista andando sozinha, o clique em uma chave cairia na vizinha.
    void imagemReduzidaExplicaSemMoverAsChaves() {
        json state = connectedState();
        json& quality = state["sessions"][0]["quality"];
        show(state);
        QVERIFY(sees("1920 × 1200 a 60 imagens por segundo"));
        const QRectF before = scene("chave-touch");
        QVERIFY(before.isValid());
        const std::map<std::string, const char*> causes = {
            {"congestion", "O cabo USB é mais estável."},
            {"thermal", "O aparelho está quente demais."},
            {"performance", "O aparelho ou o computador está sobrecarregado."}};
        for (const auto& [cause, text] : causes) {
            quality["cause"] = cause;
            show(state);
            shot(qPrintable("06-reduzida-" + QString::fromStdString(cause)));
            QVERIFY2(sees(text), cause.c_str());
            QCOMPARE(scene("chave-touch"), before);
        }
        // Logo que liga, ainda não há o que medir.
        quality.update({{"cause", "none"}, {"fps", 0}});
        show(state);
        QCOMPARE(scene("chave-touch"), before);
    }

    void funcaoEmPausaContinuaMarcada() {
        json state = connectedState();
        json& features = state["sessions"][0]["features"];
        const auto pause = [&](const char* name, const char* reason) {
            features[name] = {{"state", "off"}, {"reason", reason}, {"wanted", true}};
        };
        pause("screen", "background");
        pause("touch", "none");
        pause("playback", "link_lost");
        pause("microphone", "sensor_busy");
        pause("camera", "thermal");
        show(state);
        shot("06-em-pausa");
        for (const char* name : {"screen", "touch", "playback", "microphone", "camera"}) {
            const QQuickItem* pill = item(qPrintable(QStringLiteral("chave-") + name));
            QVERIFY2(pill->property("on").toBool() && pill->property("paused").toBool(), name);
        }
        QVERIFY(sees("Volta quando o MultiDisplay estiver aberto no aparelho."));
        QVERIFY(sees("Liga junto com a tela."));
        QVERIFY(sees("Volta com a conexão."));
        QVERIFY(sees("Volta quando o aparelho esfriar."));
        QVERIFY(sees("Parado. Outro aplicativo do aparelho está usando este recurso."));
        // Só a falha pede uma nova tentativa, e ela não exige desmarcar.
        QVERIFY(item("tentar-camera") == nullptr);
        click("tentar-microphone");
        QCOMPARE(last("set_feature")["feature"], "microphone");
        QCOMPARE(last("set_feature")["on"], true);
        click("chave-touch");
        QCOMPARE(last("set_feature")["feature"], "touch");
        QCOMPARE(last("set_feature")["on"], false);
        // Parar também garante que nada disso volta sozinho.
        QVERIFY(item("parar")->isEnabled());
        for (const char* name : {"touch", "microphone", "camera"}) features[name]["wanted"] = false;
        show(state);
        QVERIFY(!item("parar")->isEnabled());
    }

    // Sem a orientação, a pessoa acharia que a câmera não funciona.
    void cameraQueOProgramaNaoMostraTemOrientacao() {
        json state = connectedState();
        state["sessions"][0]["features"]["camera"]["state"] = "on";
        show(state);
        QVERIFY(sees("MultiDisplay Camera") && !sees("Verificar computador"));
        state["sessions"][0]["cameraReachesAll"] = false;
        show(state);
        shot("06-camera");
        QVERIFY(sees("Verificar computador"));
    }

    // O que cada sistema não oferece, ou só a pessoa pode liberar, muda de um para outro.
    void cadaSistemaExplicaOQueESoDele() {
        json state = idleState();
        state["usb"] = false;
        show(state);
        QVERIFY(sees("O acesso USB não está funcionando neste computador."));
        openTab(2);
        QVERIFY(sees("Lembrar a autorização da tela") &&
                sees("Conectar assim que o cabo for ligado"));
        state["system"] = "windows";
        show(state);
        QVERIFY(!sees("autorização") && !sees("Conectar assim que o cabo for ligado"));
        openTab(0);
        QVERIFY(sees("Tethering USB"));

        state = connectedState();
        json& ours = state["sessions"][0];
        ours["names"].update({{"speakers", ""}, {"microphone", ""}, {"camera", ""}});
        for (const char* name : {"microphone", "camera"})
            ours["features"][name].update({{"state", "unavailable"}, {"reason", "unsupported"}});
        state["system"] = "windows";
        show(state);
        shot("06-windows");
        QVERIFY(sees("Para ouvir só nele, abaixe o volume aqui."));
        QVERIFY(sees("Falta um cabo de áudio virtual neste computador."));
        QVERIFY(sees("A câmera virtual precisa do Windows 11."));

        state["system"] = "macos";
        ours["screenPhase"] = "asking";
        show(state);
        QVERIFY(sees("Responda à janela do macOS") && sees("Indisponível neste sistema."));
        ours["screenPhase"] = "closed";
        for (const char* name : {"screen", "touch"})
            ours["features"][name].update({{"state", "off"}, {"reason", "permission_denied"}});
        show(state);
        shot("06-macos");
        QVERIFY(sees("Gravação do Áudio do Sistema e da Tela") && sees("Acessibilidade"));
    }

    // ---- Vários aparelhos ----

    void cadaAparelhoEncontradoTemOSeuBotao() {
        json state = idleState();
        json phone = device(phoneKey(), "Celular", "available");
        phone["nearby"] = true;
        state["devices"] = {device(tabletKey(), "Galaxy Tab da sala", "available", "usb:1"), phone,
                            device("usb:2", "", "available", "usb:2"),
                            device(std::string(64, 'c'), "Tablet guardado", "absent")};
        show(state);
        shot("13-encontrados");
        QVERIFY(sees("No cabo, pronto para conectar."));
        QVERIFY(sees("Por perto, com o MultiDisplay aberto."));
        QVERIFY(sees("Aparelho no cabo") && sees("Ainda não foi pareado."));
        QVERIFY(!sees("Tablet guardado")); // fora de alcance, só a aba dos pareados o mostra
        for (const std::string& key : {tabletKey(), phoneKey(), std::string("usb:2")}) {
            click(("connect-" + key).c_str());
            QCOMPARE(last("connect")["device"], key);
        }
        json& unknown = state["devices"][2];
        for (const char* status : {"switching", "waiting_app", "opening"}) {
            unknown["status"] = status;
            show(state);
            click("cancel-usb:2");
            QCOMPARE(last("cancel")["device"], "usb:2");
        }
        // O que falhou diz por quê e pode ser tentado de novo, sem atrapalhar os outros.
        unknown.update({{"status", "available"}, {"reason", "timeout"}});
        state["devices"][0]["status"] = "no_access";
        show(state);
        shot("13-com-falhas");
        QVERIFY(sees("O aparelho não respondeu a tempo."));
        QVERIFY(sees("O sistema negou o acesso ao cabo."));
        QVERIFY(item(("connect-" + tabletKey()).c_str()) != nullptr);
        QVERIFY(item("connect-usb:2") != nullptr);
        show(idleState());
    }

    void cadaAparelhoConectadoTemASuaTelaEOSeuPainel() {
        json state = twoConnectedState();
        json& phone = state["sessions"][1];
        phone["features"]["camera"].update({{"state", "on"}, {"wanted", true}});
        show(state);
        placeBoth({3440, 0, 1536, 960}, {4976, 0, 864, 1536});
        shot("14-dois");
        QVERIFY(item(kScreen) != nullptr && item(kPhoneScreen) != nullptr);
        QVERIFY(!scene(kScreen).intersects(scene(kPhoneScreen)));
        QVERIFY(item("monitor-Virtual-MultiDisplay-1") == nullptr);
        // O que cada um usa fica à vista mesmo sem o painel dele aberto.
        QVERIFY(sees("Conectado pelo cabo."));
        QVERIFY(sees("Conectado pela rede local. Em uso: câmera."));
        QCOMPARE(titled(), QStringLiteral("Galaxy Tab da sala"));
        QVERIFY(sees("MultiDisplay Speakers”"));

        click(("situacao-de-" + phoneKey()).c_str());
        shot("14-segundo");
        QCOMPARE(titled(), QStringLiteral("Celular"));
        QVERIFY(sees("MultiDisplay Camera 2") && !sees("MultiDisplay Speakers”"));
        click("chave-camera");
        QCOMPARE(last("set_feature")["device"], phoneKey());
        QCOMPARE(last("set_feature")["on"], false);
        click("opcao-fluidity");
        QCOMPARE(last("set_profile")["device"], phoneKey());
        click("opcao-portrait");
        click("opcao-2");
        // Ainda sem aplicar, trocar de aparelho desiste da mudança: ela não pode ir para o outro.
        click(("situacao-de-" + tabletKey()).c_str());
        QVERIFY(item("aplicar") == nullptr);
        click(("situacao-de-" + phoneKey()).c_str());
        QVERIFY(item("aplicar") == nullptr);
        click("opcao-portrait");
        click("aplicar");
        QCOMPARE(last("set_orientation")["device"], phoneKey());

        click(("disconnect-" + tabletKey()).c_str());
        QCOMPARE(last("disconnect")["device"], tabletKey());
        click("parar");
        QVERIFY(!last("stop_sharing").contains("device")); // parar vale para todos
        show(idleState());
    }

    void telaDeUmAparelhoEncostaNaDoOutro() {
        show(idleState());
        show(twoConnectedState());
        placeBoth({3440, 0, 1536, 960}, {3440, 960, 864, 1536});
        QCOMPARE(
            noticed(),
            QStringLiteral("Arraste as telas dos aparelhos para onde elas estão na sua mesa."));
        const std::ptrdiff_t before = count("arrange");
        // Começar a arrastar já põe o aparelho em evidência.
        drag({4990, 10}, [&] { QCOMPARE(titled(), QStringLiteral("Celular")); }, 20, kPhoneScreen);
        shot("14-encostada");
        QCOMPARE(count("arrange"), before + 1);
        const json asked = last("arrange");
        QCOMPARE(asked["device"], phoneKey());
        QCOMPARE(asked["neighbor"], "multidisplay:1");
        QCOMPARE(asked["side"], "right");
        QCOMPARE(asked["align"], "start");
        placeBoth({3440, 0, 1536, 960}, {4976, 0, 864, 1536});
        QCOMPARE(noticed(), QStringLiteral("Agora a tela de Celular fica à direita da tela de "
                                           "Galaxy Tab da sala, alinhada em cima."));
        click("desfazer");
        QCOMPARE(last("arrange")["device"], phoneKey());
        QCOMPARE(last("arrange")["side"], "below");
        // Com as setas, a mudança espera um instante, e nesse meio-tempo a pessoa pode ir para o outro.
        item(kPhoneScreen)->forceActiveFocus();
        QTest::keyClick(window_, Qt::Key_Left);
        item(kScreen)->forceActiveFocus();
        QCOMPARE(titled(), QStringLiteral("Galaxy Tab da sala"));
        const std::ptrdiff_t moved = count("arrange");
        QTRY_COMPARE(count("arrange"), moved + 1);
        QCOMPARE(last("arrange")["device"], phoneKey());
        show(idleState());
    }

    // Fechadas, as telas de dois aparelhos ficariam uma sobre a outra, e só uma seria vista.
    void telasFechadasNaoSeCobrem() {
        json state = twoConnectedState();
        for (json& each : state["sessions"]) {
            each.update({{"screenPhase", "asking"}, {"screenOutput", ""}});
            each["preferences"].erase("side");
        }
        show(state);
        item("mesa")->setProperty("screens", QVariantList{screen("DP-2", {0, 0, 3440, 1440})});
        settle();
        QVERIFY(!scene(kScreen).intersects(scene(kPhoneScreen)));
        QCOMPARE(noticed(),
                 QStringLiteral("Autorize a tela de Galaxy Tab da sala na janela do sistema."));
        show(idleState());
    }

    // Quem volta sozinho, depois de uma queda, não toma o lugar do aparelho que a pessoa está usando.
    void soQuemAPessoaMandouConectarEntraEmEvidencia() {
        json waiting = connectedState();
        json row = device(phoneKey(), "Celular", "available");
        row["nearby"] = true;
        waiting["devices"].push_back(row);
        show(idleState());
        show(waiting);
        show(twoConnectedState());
        QCOMPARE(titled(), QStringLiteral("Galaxy Tab da sala"));
        show(waiting);
        click(("connect-" + phoneKey()).c_str());
        show(twoConnectedState());
        QCOMPARE(titled(), QStringLiteral("Celular"));
        // Se ele cai, o painel volta ao que ficou, mas um clique já a caminho não liga nada nele.
        const std::ptrdiff_t before = count("set_feature");
        send(waiting);
        QTRY_VERIFY(item("titulo-do-painel") == nullptr);
        QTest::qWait(100);
        QTest::mouseClick(window_, Qt::LeftButton, {}, scene("chave-touch").center().toPoint());
        settle();
        QCOMPARE(count("set_feature"), before);
        show(idleState());
    }

    void pedidoDizDeQueAparelhoVeio() {
        json state = twoConnectedState();
        state["sessions"][0]["approvals"] = {"touch"};
        state["sessions"][1]["approvals"] = {"touch"};
        show(state);
        shot("14-pedidos");
        QVERIFY(sees("Galaxy Tab da sala pede para controlar a tela dele por toque."));
        QVERIFY(sees("Celular pede para controlar a tela dele por toque."));
        const std::ptrdiff_t before = count("answer_approval");
        const QPoint allow = scene("permitir").center().toPoint();
        click("permitir");
        QCOMPARE(last("answer_approval")["device"], tabletKey());
        // Respondido o primeiro, o segundo toma o lugar dele. Um clique duplo não pode valer para os
        // dois.
        state["sessions"][0]["approvals"] = json::array();
        show(state);
        QTest::mouseClick(window_, Qt::LeftButton, {}, allow);
        settle();
        QCOMPARE(count("answer_approval"), before + 1);
        click("permitir");
        QCOMPARE(last("answer_approval")["device"], phoneKey());
        show(idleState());
    }

    void nivelDaVozEDoAparelhoEmEvidencia() {
        json state = twoConnectedState();
        for (json& each : state["sessions"])
            each["features"]["microphone"].update({{"state", "on"}, {"wanted", true}});
        show(state);
        for (const auto& [key, level] : {std::pair{tabletKey(), 0.25}, std::pair{phoneKey(), 0.75}})
            server_->broadcast(json{{"event", "level"}, {"device", key}, {"level", level}}.dump());
        const auto shown = [&] { return item("nivel-da-voz")->property("value").toDouble(); };
        QTRY_COMPARE(shown(), 0.25);
        click(("situacao-de-" + phoneKey()).c_str());
        QTRY_COMPARE(shown(), 0.75);
        show(idleState());
    }

    void relatorioTrazTodosOsAparelhos() {
        show(twoConnectedState());
        openTab(2);
        window_->resize(1000, 1100);
        settle();
        const std::ptrdiff_t before = count("metrics");
        click("relatorio");
        QTRY_COMPARE(count("metrics"), before + 2);
        const auto copied = [] { return QGuiApplication::clipboard()->text(); };
        QTRY_VERIFY(copied().contains(QString::fromStdString(tabletKey())) &&
                    copied().contains(QString::fromStdString(phoneKey())));
        show(idleState());
        click("relatorio");
        QTRY_COMPARE(copied(), QStringLiteral("Nenhum aparelho conectado."));
        window_->resize(1000, 700);
        openTab(0);
    }

    // ---- A mesa ----

    // O sistema mostra as telas como em um computador de verdade: um monitor largo e a do aparelho.
    void arrastarMudaATelaDeLugar() {
        connectAt({3440, 0, 1536, 960});
        QCOMPARE(noticed(),
                 QStringLiteral("Arraste a tela do aparelho para onde ela está na sua mesa."));
        // Até a borda de baixo, perto do meio. No caminho todo ela fica encostada no monitor.
        const std::ptrdiff_t before = count("arrange");
        drag({940, 1520}, [&] {
            const QRectF monitor = scene("monitor-DP-2");
            const QRectF ours = scene(kScreen);
            QVERIFY(!monitor.intersects(ours));
            QVERIFY(monitor.adjusted(-5, -5, 5, 5).intersects(ours));
            QVERIFY(noticed().startsWith(QStringLiteral("Vai ficar ")));
            QCOMPARE(count("arrange"), before); // nada muda no computador antes de soltar
        });
        QVERIFY(item("alinhamento") == nullptr);
        QCOMPARE(count("arrange"), before + 1);
        const json asked = last("arrange");
        QCOMPARE(asked["device"], tabletKey());
        QCOMPARE(asked["side"], "below");
        QCOMPARE(asked["align"], "center"); // o ímã desfez a diferença
        QCOMPARE(asked["shift"], 0);
        QCOMPARE(asked["neighbor"], "DP-2");
        QCOMPARE(asked["scale"], 1.25);
        shot("07-mover");
        // O sistema atende: a tela aparece no lugar novo e dá para desfazer.
        placeScreens({952, 1440, 1536, 960});
        QCOMPARE(
            noticed(),
            QStringLiteral("Agora a tela do aparelho fica abaixo do computador, centralizada."));
        shot("07-movida");
        click("desfazer");
        QCOMPARE(count("arrange"), before + 2);
        QCOMPARE(last("arrange")["side"], "right");
        QCOMPARE(last("arrange")["align"], "start");
        placeScreens({3440, 0, 1536, 960});
        // Soltar onde já estava não pede nada.
        drag({3460, 20}, [] {});
        QCOMPARE(count("arrange"), before + 2);
    }

    void longeDosEncaixesValeOPontoEscolhido() {
        // Num movimento rápido, ou num computador ocupado, o mouse chega aos saltos.
        for (const int steps : {20, 1}) {
            connectAt({3440, 0, 1536, 960});
            const std::ptrdiff_t before = count("arrange");
            drag({500, 1500}, [] {}, steps);
            QCOMPARE(count("arrange"), before + 1);
            QCOMPARE(last("arrange")["side"], "below");
            // O centro, em 952, é a referência mais próxima.
            QCOMPARE(last("arrange")["align"], "center");
            const double shift = last("arrange")["shift"];
            QVERIFY2(std::abs(952 + shift - 500) < 25, qPrintable(QString::number(shift)));
        }
    }

    void setasMudamATelaDeLugar() {
        connectAt({3440, 0, 1536, 960});
        const std::ptrdiff_t before = count("arrange");
        item(kScreen)->forceActiveFocus();
        // Três setas seguidas valem uma mudança só.
        for (const Qt::Key key : {Qt::Key_Down, Qt::Key_Down, Qt::Key_Down}) {
            QTest::keyClick(window_, key);
            QTest::qWait(100);
        }
        QCOMPARE(noticed(), QStringLiteral("Vai ficar abaixo do computador, alinhada à direita."));
        QCOMPARE(count("arrange"), before);
        QTRY_COMPARE(count("arrange"), before + 1);
        QCOMPARE(last("arrange")["side"], "below");
        QCOMPARE(last("arrange")["align"], "end");
        placeScreens({1904, 1440, 1536, 960});
        // Enter não espera; Esc desiste.
        QTest::keyClick(window_, Qt::Key_Up);
        QTest::keyClick(window_, Qt::Key_Return);
        QTRY_COMPARE(count("arrange"), before + 2);
        QCOMPARE(last("arrange")["side"], "above");
        placeScreens({1904, -960, 1536, 960});
        QTest::keyClick(window_, Qt::Key_Left);
        QTest::keyClick(window_, Qt::Key_Escape);
        QTest::qWait(900);
        QCOMPARE(count("arrange"), before + 2);
    }

    void sistemaQueNaoMoveATelaEAvisado() {
        connectAt({3440, 0, 1536, 960});
        json state = connectedState();
        const QRectF home = scene(kScreen);
        drag({-1500, 300}, [] {});
        QCOMPARE(last("arrange")["side"], "left");
        state["sessions"][0]["misplaced"] = true;
        show(state);
        // A mesa mostra onde a tela está, e não onde a pessoa a queria.
        QTRY_COMPARE_WITH_TIMEOUT(
            noticed(),
            QStringLiteral("O sistema não moveu a tela. Mude a posição nos ajustes de tela dele."),
            6000);
        QTRY_COMPARE(scene(kScreen).topLeft(), home.topLeft());
        shot("07-recusada");
        click("ajustes-do-sistema");
        QVERIFY(!last("open_display_settings").is_null());
    }

    void telaDuplicadaDizComoEstender() {
        connectAt({3440, 0, 1536, 960});
        json state = connectedState();
        state["sessions"][0]["mirrored"] = true;
        state["sessions"][0]["screenOutput"] = "";
        show(state);
        QTRY_VERIFY(noticed().contains(QStringLiteral("Windows + P")));
        shot("07-duplicada");
        // Sem lugar próprio, não há para onde arrastá-la.
        const std::ptrdiff_t before = count("arrange");
        drag({-1500, 300}, [] {});
        QCOMPARE(count("arrange"), before);
        state["sessions"][0]["mirrored"] = false;
        show(state);
        QTRY_VERIFY(!noticed().contains(QStringLiteral("Windows + P")));
    }

    // Mudar a escala mexe nas janelas abertas e espera a confirmação. A posição continua a mesma.
    void escalaPedeConfirmacaoEMantemOLugar() {
        connectAt({1072, 1440, 1536, 960});
        const std::ptrdiff_t before = count("arrange");
        click("opcao-1.5");
        shot("07-escala");
        QCOMPARE(count("arrange"), before);
        click("aplicar");
        QCOMPARE(count("arrange"), before + 1);
        const json asked = last("arrange");
        QCOMPARE(asked["scale"], 1.5);
        QCOMPARE(asked["side"], "below");
        QCOMPARE(asked["align"], "center");
        QCOMPARE(asked["shift"], 120);
    }

    void comVariosMonitoresDizEmQualDelesEncosta() {
        show(connectedState());
        QVariantList screens{screen("DP-1", {0, 0, 1920, 1080}, "U2419H"),
                             screen("HDMI-1", {1920, 0, 1280, 1024}, "L1718S"),
                             screen("Virtual-MultiDisplay", {3200, 0, 1536, 960})};
        item("mesa")->setProperty("screens", screens);
        settle();
        QVERIFY(sees("U2419H") && sees("L1718S"));
        shot("07-dois-monitores");
        drag({200, 1100}, [] {});
        QCOMPARE(last("arrange")["neighbor"], "DP-1");
        screens.back() = screen("Virtual-MultiDisplay", {192, 1080, 1536, 960});
        item("mesa")->setProperty("screens", screens);
        QTRY_COMPARE(noticed(),
                     QStringLiteral(
                         "Agora a tela do aparelho fica abaixo do monitor U2419H, centralizada."));
        placeScreens({3440, 0, 1536, 960});
        show(idleState());
    }

    // A tela nova aparece no sistema antes de o agente dizer que ela é a do aparelho.
    void telaRecemCriadaNaoViraMaisUmMonitor() {
        json state = connectedState();
        state["sessions"][0]["screenPhase"] = "asking";
        state["sessions"][0]["screenOutput"] = "";
        show(state);
        item("mesa")->setProperty("screens", QVariantList{screen("DP-2", {0, 0, 3440, 1440})});
        settle();
        QCOMPARE(noticed(), QStringLiteral("Autorize a tela do aparelho na janela do sistema."));
        state["sessions"][0]["screenPhase"] = "open";
        show(state);
        placeScreens({3440, 0, 1536, 960});
        QVERIFY(item("monitor-DP-2") != nullptr);
        QVERIFY(item("monitor-Virtual-MultiDisplay") == nullptr);
        show(connectedState());
        QVERIFY(item("monitor-Virtual-MultiDisplay") == nullptr);
        show(idleState());
    }

    void aparelhosEAjustes() {
        json state = connectedState();
        show(state);
        openTab(1);
        QVERIFY(item("perguntar") == nullptr); // sem permissão guardada, não há o que retirar
        state["devices"][0]["touchAllowed"] = true;
        show(state);
        shot("08-permissao");
        click("perguntar");
        QCOMPARE(last("ask_again")["device"], tabletKey());
        click("revogar");
        QVERIFY(last("forget").is_null()); // primeiro clique só pergunta
        shot("08-aparelhos");
        click("revogar");
        QCOMPARE(last("forget")["device"], tabletKey());
        // Se ele parear de novo, a linha não pode voltar com a confirmação pela metade.
        QCOMPARE(item("revogar")->property("text").toString(), QStringLiteral("Revogar"));
        openTab(2);
        window_->resize(1000, 1100); // tudo à vista, sem rolar
        settle();
        click("diagnostico");
        QVERIFY(!last("diagnose").is_null());
        QTRY_VERIFY(sees("Falta a regra de acesso."));
        shot("09-ajustes");
        window_->resize(1000, 700);
        openTab(0);
    }

    // Durante uma sessão, o estado chega a cada segundo.
    void nomeEmEdicaoSobreviveAUmEstadoNovo() {
        json state = connectedState();
        show(state);
        openTab(2);
        click("nome");
        QTest::keyClick(window_, Qt::Key_End);
        QTest::keyClick(window_, 'x');
        state["sessions"][0]["metrics"]["screenFps"] = 59.5;
        show(state);
        QCOMPARE(item("nome")->property("text").toString(), QStringLiteral("MultiDisplay-ab12x"));
        click("salvar-nome");
        QCOMPARE(last("set_settings")["displayName"], "MultiDisplay-ab12x");
        // Um nome trocado pela linha de comando aparece aqui.
        state["settings"]["displayName"] = "Sala 3";
        show(state);
        QCOMPARE(item("nome")->property("text").toString(), QStringLiteral("Sala 3"));
        openTab(0);
        show(idleState());
    }

    void nomeDoAparelhoNuncaViraMarcacao() {
        const std::string hostile = "<h1>Oi</h1><img src='http://192.0.2.1/x.png'>";
        json state = connectedState();
        state["sessions"][0]["device"]["name"] = hostile;
        state["devices"][0]["name"] = hostile;
        show(state);
        const auto plainTexts = [&] {
            int found = 0;
            for (const QQuickItem* candidate : visibleItems()) {
                const QVariant format = candidate->property("textFormat");
                if (!format.isValid() || !candidate->property("text").toString().contains("<h1>"))
                    continue;
                if (format.toInt() != Qt::PlainText) return -1;
                ++found;
            }
            return found;
        };
        QCOMPARE(plainTexts(), 2); // na mesa e na lista
        openTab(1);
        QCOMPARE(plainTexts(), 1);
        openTab(0);
        state = twoConnectedState();
        for (json& each : state["sessions"]) {
            each["device"]["name"] = hostile;
            each["approvals"] = {"touch"};
            each["screenPhase"] = "asking";
        }
        for (json& each : state["devices"]) each["name"] = hostile;
        show(state);
        // Duas vezes na mesa, na lista e nos pedidos; uma no painel e uma no aviso da mesa.
        QCOMPARE(plainTexts(), 8);
        state = idleState();
        state["pairing"]["asking"] = true;
        state["pairing"]["name"] = hostile;
        show(state);
        shot("12-nome-hostil");
        QCOMPARE(plainTexts(), 1);
        show(idleState());
    }

    // As fotos da página do projeto, guardadas em site/assets/imagens.
    void fotosDaPagina() {
        json state = connectedState();
        state["sessions"][0]["device"]["name"] = state["devices"][0]["name"] = "Tablet da sala";
        for (const char* name : {"touch", "microphone"})
            state["sessions"][0]["features"][name].update({{"state", "on"}, {"wanted", true}});
        show(state);
        item("mesa")->setProperty(
            "screens", QVariantList{screen("DP-2", {0, 0, 1920, 1080}),
                                    screen("Virtual-MultiDisplay", {1920, 0, 1536, 960})});
        auto* theme = engine_->singletonInstance<QObject*>("MultiDisplay", "Theme");
        for (const bool dark : {true, false}) {
            QVERIFY(theme != nullptr && theme->setProperty("dark", dark));
            settle();
            shot(dark ? "janela-escura" : "janela-clara");
        }
        show(idleState());
    }

    void temaEscuro() {
        auto* theme = engine_->singletonInstance<QObject*>("MultiDisplay", "Theme");
        QVERIFY(theme != nullptr && theme->setProperty("dark", true));
        json state = connectedState();
        state["sessions"][0]["screen"] = {{"width", 1080}, {"height", 1920}};
        state["placement"] = false;
        show(state);
        shot("10-escuro");
        show(idleState());
        shot("11-escuro-inicio");
    }

    // Depois de uma atualização, o agente antigo sai, mas nunca no meio de uma sessão.
    void agenteDeOutraVersaoDaLugarAoNovo() {
        json state = connectedState();
        state["version"] = "0.0.9";
        show(state);
        QVERIFY(last("quit").is_null());
        state = idleState();
        state["version"] = "0.0.9";
        send(state);
        QTRY_VERIFY(!last("quit").is_null());
        show(idleState());
    }

    // Até a versão 0.1, o agente atendia um aparelho só, e esta janela não entende a conexão dele.
    void agenteAntigoComAparelhoConectadoPedeParaReiniciar() {
        const std::ptrdiff_t before = count("quit");
        json state = idleState();
        state.erase("sessions");
        state["version"] = "0.1.4";
        state["session"] = {{"phase", "connected"}};
        send(state);
        QTRY_VERIFY(agent()->outdated());
        settle();
        shot("15-atualizado");
        QVERIFY(sees("O MultiDisplay foi atualizado"));
        QVERIFY(item("mesa") == nullptr);
        QCOMPARE(count("quit"), before); // quem encerra a conexão do outro é a pessoa
        click("reiniciar");
        QCOMPARE(count("quit"), before + 1);
        show(idleState());
        QVERIFY(!agent()->outdated() && item("mesa") != nullptr);
    }

    // "Encerrar" pede ao agente que saia e fecha o programa no mesmo instante.
    void ultimoPedidoChegaMesmoComOProgramaFechando() {
        {
            AgentClient leaving;
            QTRY_VERIFY(leaving.ready());
            leaving.call(QStringLiteral("cancel"));
        }
        QTRY_VERIFY(!last("cancel").is_null());
    }

    // Quem abre a janela e a fecha em seguida ainda encontra o agente sem canal.
    void encerrarAlcancaOAgenteQueAindaEstaAbrindo() {
        const std::ptrdiff_t before = count("quit");
        server_.reset();
        bool opened = false;
        std::thread opening([&] {
            std::this_thread::sleep_for(std::chrono::milliseconds{300});
            opened = openServer();
        });
        AgentClient().quitAgent();
        opening.join();
        QVERIFY(opened);
        QTRY_COMPARE(count("quit"), before + 1);
        // A janela do ensaio também perdeu a ligação, e só agora vai perceber.
        QTRY_VERIFY(!agent()->ready());
        QTRY_VERIFY(agent()->ready());
    }

    // A janela precisa iniciar outro agente quando o seu cai.
    void agenteQueCaiuVoltaAAbrir() {
        QFile::remove(launched_);
        // Um diagnóstico em andamento se perde na queda, e o botão precisa voltar a valer.
        stuck_ = true;
        openTab(2);
        window_->resize(1000, 1100);
        settle();
        QQuickItem* check = item("diagnostico");
        click("diagnostico");
        QVERIFY(!check->isEnabled());

#ifdef Q_OS_WIN
        server_.reset();
#else
        // Em uma queda, o arquivo do canal fica para trás. Fora do caminho, ele escapa da limpeza.
        const std::string path = md::ipc::agentAddress();
        std::filesystem::rename(path, path + ".sobra");
        server_.reset();
        std::filesystem::rename(path + ".sobra", path);
#endif
        QTRY_VERIFY(QFile::exists(launched_));
        QVERIFY(check->isEnabled());
    }

    void agenteAusenteTemOrientacao() {
        QTRY_VERIFY(!agent()->ready());
        QTest::qWait(200);
        shot("12-sem-agente");
        engine_.reset();
    }
};

QTEST_MAIN(UiTest)
#include "ui_test.moc"
