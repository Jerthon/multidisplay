// Arrasta a tela de um aparelho na janela do MultiDisplay e confere que ela muda de lugar no sistema.
// Janela, agente e área de trabalho são os de verdade; quem o chama já conectou aparelhos simulados.
// Argumento: o número do aparelho.
#include <QGuiApplication>
#include <QJSValue>
#include <QQmlApplicationEngine>
#include <QQmlExtensionPlugin>
#include <QQuickItem>
#include <QQuickWindow>
#include <QScreen>
#include <QTest>
#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <utility>

#include "probe.hpp"

Q_IMPORT_QML_PLUGIN(MultiDisplayPlugin)

using md::test::check;

namespace {

QQuickItem* find(QQuickItem* root, const QString& name) {
    if (root->objectName() == name) return root;
    for (QQuickItem* child : root->childItems()) {
        if (QQuickItem* found = find(child, name)) return found;
    }
    return nullptr;
}

QRectF inScene(const QQuickItem* item) {
    return item->mapRectToScene(item->boundingRect());
}

QPoint middleOf(const QQuickItem* item) {
    return inScene(item).center().toPoint();
}

void drag(QQuickWindow* window, QPoint from, QPoint to) {
    QTest::mousePress(window, Qt::LeftButton, {}, from);
    for (int step = 1; step <= 20; ++step) {
        QTest::mouseMove(window, from + (to - from) * step / 20);
        QTest::qWait(16);
    }
    QTest::mouseRelease(window, Qt::LeftButton, {}, to);
}

} // namespace

int main(int argc, char** argv) {
    const QGuiApplication app(argc, argv);
    QQmlApplicationEngine engine;
    engine.loadFromModule("MultiDisplay", "Main");
    if (!check(!engine.rootObjects().isEmpty(), "a janela abre")) return 1;
    auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().constFirst());
    const auto item = [&](const QString& name) { return find(window->contentItem(), name); };
    // Como a mesa conhece cada aparelho. O de número N é "multidisplay:N".
    const auto tablets = [&] {
        const QQuickItem* desk = item("mesa");
        return desk != nullptr ? desk->property("tablets").value<QJSValue>().toVariant().toList()
                               : QVariantList();
    };
    const auto text = [](const QVariant& tablet, const char* field) {
        return tablet.toMap()[QLatin1String(field)].toString();
    };
    const auto named = [&] {
        return std::ranges::none_of(
            tablets(), [&](const QVariant& tablet) { return text(tablet, "output").isEmpty(); });
    };
    if (!check(QTest::qWaitFor([&] { return !tablets().isEmpty() && named(); }, 15'000),
               "o agente diz qual é a tela de cada aparelho")) {
        return 1;
    }
    const QString alias = QStringLiteral("multidisplay:%1").arg(argc > 1 ? argv[1] : "1");
    const QString drawing = "tela-" + alias;
    // A mesa só é fiel se o sistema e o agente chamarem as telas pelos mesmos nomes.
    std::map<QString, QScreen*> screens; // por apelido; o monitor fica sem nenhum
    for (QScreen* screen : QGuiApplication::screens()) {
        QString owner;
        for (const QVariant& tablet : tablets()) {
            if (text(tablet, "output") == screen->name()) owner = text(tablet, "alias");
        }
        screens[owner] = screen;
    }
    if (!check(std::cmp_equal(screens.size(), tablets().size() + 1) && screens.contains(alias) &&
                   screens.contains(QString()),
               "a janela encontra todas as telas no sistema")) {
        for (const QScreen* screen : QGuiApplication::screens()) qInfo() << screen->name();
        return 1;
    }
    const QScreen* ours = screens[alias];
    const QScreen* main = screens[QString()];
    const auto offset = [&] { return ours->geometry().topLeft() - main->geometry().topLeft(); };
    // Cada tela desenhada tem de estar onde o sistema pôs a de verdade.
    const auto faithful = [&] {
        const QPointF corner = inScene(item("monitor-" + main->name())).topLeft();
        return std::ranges::all_of(screens, [&](const auto& each) {
            if (each.first.isEmpty()) return true;
            const QPointF drawn = (inScene(item("tela-" + each.first)).topLeft() - corner) /
                                  item("mesa")->property("ratio").toDouble();
            const QPointF error =
                drawn - QPointF(each.second->geometry().topLeft() - main->geometry().topLeft());
            if (std::hypot(error.x(), error.y()) < 3) return true;
            qDebug() << each.first << "desenhada a" << error << "de onde está";
            return false;
        });
    };
    // Recém-aberta, a janela ainda arruma e anima a mesa: só dá para mirar nela parada.
    const auto still = [&] {
        const auto look = [&] { return std::pair{inScene(item("mesa")), inScene(item(drawing))}; };
        const auto first = look();
        QTest::qWait(300);
        return look() == first;
    };
    check(QTest::qWaitFor([&] { return still() && faithful(); }, 8'000),
          "a mesa mostra cada tela onde ela está de verdade");

    const QPoint before = offset();
    const QQuickItem* monitor = item("monitor-" + main->name());
    const QQuickItem* tablet = item(drawing);
    // Para a esquerda do monitor, quase no meio: o encaixe completa. Com várias telas o desenho é
    // pequeno, e poucos pontos a mais já ficariam mais perto do alinhamento de cima.
    const QPoint target(static_cast<int>(inScene(monitor).left() - inScene(tablet).width() / 2) - 6,
                        middleOf(monitor).y() + 2);
    drag(window, middleOf(tablet), target);
    const auto atLeft = [&] {
        const QRect a = ours->geometry();
        const QRect b = main->geometry();
        return a.x() + a.width() == b.x() &&
               std::abs(a.y() + a.height() / 2.0 - b.y() - b.height() / 2.0) <= 1;
    };
    if (!check(QTest::qWaitFor(atLeft, 8'000), "solta à esquerda, ela vai para lá no sistema")) {
        qInfo() << ours->geometry() << main->geometry();
    }
    const auto notice = [&] { return item("aviso-da-mesa")->property("text").toString(); };
    check(QTest::qWaitFor(
              [&] {
                  return notice().startsWith(QStringLiteral("Agora a tela d")) &&
                         notice().endsWith(
                             QStringLiteral(" fica à esquerda do computador, centralizada."));
              },
              3'000),
          "a janela conta onde ela ficou");
    check(QTest::qWaitFor(faithful, 3'000), "o desenho acompanha a posição nova");
    if (const char* folder = std::getenv("MD_UI_SHOTS")) {
        window->grabWindow().save(
            QStringLiteral("%1/20-mesa-com-%2.png").arg(folder).arg(tablets().size()));
    }

    QTest::mouseClick(window, Qt::LeftButton, {}, middleOf(item("desfazer")));
    check(QTest::qWaitFor([&] { return offset() == before; }, 8'000), "desfazer a leva de volta");

    item(drawing)->forceActiveFocus();
    QTest::keyClick(window, Qt::Key_Left);
    QTest::keyClick(window, Qt::Key_Return);
    check(QTest::qWaitFor([&] { return offset() != before; }, 8'000), "as setas também a movem");
    return md::test::failures == 0 ? 0 : 1;
}
