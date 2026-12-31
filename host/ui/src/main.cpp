// Interface do MultiDisplay Host. Cliente fino do agente: pode fechar sem afetar a sessão.
#include <QApplication>
#include <QLocalServer>
#include <QLocalSocket>
#include <QQmlApplicationEngine>
#include <QQmlExtensionPlugin>
#include <QQuickWindow>

#include "agent_client.hpp"
#include "md/agent/ipc.hpp"
#include "tray.hpp"

// O módulo QML é estático e precisa ser puxado para o binário.
Q_IMPORT_QML_PLUGIN(MultiDisplayPlugin)

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("MultiDisplay"));
    QApplication::setApplicationDisplayName(QStringLiteral("MultiDisplay"));
    QApplication::setApplicationVersion(QStringLiteral(MD_VERSION));
    QApplication::setDesktopFileName(QStringLiteral("br.multidisplay.Host"));
#ifndef Q_OS_MACOS // lá, trocaria o ícone do pacote, bem maior, na barra de programas
    QApplication::setWindowIcon(QIcon(QStringLiteral(":/marca/icone.png")));
#endif

    // Abrir de novo apenas traz a janela existente.
    const QString address = QString::fromStdString(md::ipc::interfaceAddress());
    QLocalSocket other;
    other.connectToServer(address);
    if (other.waitForConnected(200)) return 0;
    if (!md::ipc::prepareAddresses()) {
        qCritical("MultiDisplay: $XDG_RUNTIME_DIR não aponta para uma pasta só desta conta.");
        return 1;
    }
    QLocalServer server;
    server.setSocketOptions(QLocalServer::UserAccessOption);
    QLocalServer::removeServer(address);
    server.listen(address);

    QQmlApplicationEngine engine;
    engine.loadFromModule("MultiDisplay", "Main");
    if (engine.rootObjects().isEmpty()) return 1;
    auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().constFirst());
    auto* agent = engine.singletonInstance<AgentClient*>("MultiDisplay", "Agent");

    Tray tray(*agent, *window);
    QObject::connect(&server, &QLocalServer::newConnection, [&] {
        delete server.nextPendingConnection();
        tray.showWindow();
    });
    // Com bandeja, fechar a janela só a esconde. Sem ela, encerra tudo: não haveria indicador.
    const bool hides = QSystemTrayIcon::isSystemTrayAvailable();
    QApplication::setQuitOnLastWindowClosed(!hides);
    if (!hides) {
        QObject::connect(&app, &QGuiApplication::lastWindowClosed, [&] { agent->quitAgent(); });
    }
#ifdef Q_OS_MACOS
    // Abrir de novo não cria outro processo: só traz este para a frente.
    QObject::connect(&app, &QGuiApplication::applicationStateChanged,
                     [&](Qt::ApplicationState now) {
                         if (now == Qt::ApplicationActive && !window->isVisible())
                             tray.showWindow();
                     });
    // Comando-Q encerra a janela sem passar pelo menu, e o agente ficaria sem indicador.
    QObject::connect(&app, &QCoreApplication::aboutToQuit, [&] { agent->quitAgent(); });
#endif
    return QApplication::exec();
}
