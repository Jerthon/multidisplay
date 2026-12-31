// Ícone na barra do sistema: o indicador que continua à vista com a janela fechada.
#include "tray.hpp"

#include <QCoreApplication>
#include <QPainter>
#include <QQuickWindow>
#include <utility>

#include "agent_client.hpp"

Tray::Tray(AgentClient& agent, QQuickWindow& window) : agent_(agent), window_(window) {
    menu_.addAction(tr("Abrir MultiDisplay"), this, &Tray::showWindow);
    stop_ = menu_.addAction(tr("Parar compartilhamento"), this,
                            [this] { agent_.call(QStringLiteral("stop_sharing")); });
    separator_ = menu_.addSeparator();
    // Sair encerra também o agente: nada pode continuar compartilhado sem um indicador visível.
    menu_.addAction(tr("Encerrar"), this, [this] {
        agent_.quitAgent();
        QCoreApplication::quit();
    });
    icon_.setContextMenu(&menu_);
    icon_.setIcon(icon(false));
#ifndef Q_OS_MACOS // lá, este clique já abre o menu
    connect(&icon_, &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason r) {
        if (r == QSystemTrayIcon::Trigger) showWindow();
    });
#endif
    connect(&agent_, &AgentClient::stateChanged, this, &Tray::refresh);
    refresh();
    icon_.show();
}

void Tray::showWindow() {
    window_.show();
    window_.raise();
    window_.requestActivate();
}

QIcon Tray::icon(bool sharing) {
    QPixmap image(QStringLiteral(":/marca/icone.png"));
    if (sharing) {
        QPainter painter(&image);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(QPen(Qt::white, image.width() / 24.0));
        painter.setBrush(QColor(0xd9, 0x2d, 0x20));
        const double side = image.width() * 0.42;
        painter.drawEllipse(QRectF(image.width() - side - 4, 4, side, side));
    }
    return QIcon(image);
}

void Tray::offer(const QStringList& devices) {
    // Refeito só quando a lista muda: o estado chega a cada segundo, e o menu pode estar aberto.
    if (devices == offered_) return;
    offered_ = devices;
    qDeleteAll(disconnect_);
    disconnect_.clear();
    for (qsizetype i = 0; i < devices.size(); i += 2) {
        const QString& key = devices[i];
        // Em um menu, "&" marca a tecla de atalho.
        QString name = devices[i + 1];
        auto* action =
            new QAction(tr("Desconectar %1").arg(name.replace('&', QLatin1String("&&"))), &menu_);
        connect(action, &QAction::triggered, this,
                [this, key] { agent_.call(QStringLiteral("disconnect"), {{"device", key}}); });
        menu_.insertAction(separator_, action);
        disconnect_ << action;
    }
}

void Tray::refresh() {
    const QVariantMap state = agent_.state();
    QStringList devices;
    QStringList situations;
    bool sharing = false;
    bool stoppable = false;
    bool asking = state["pairing"].toMap()["asking"].toBool();
    for (const QVariant& item : state["sessions"].toList()) {
        const QVariantMap session = item.toMap();
        const QVariantMap device = session["device"].toMap();
        const QVariantMap features = session["features"].toMap();
        QStringList active;
        for (const auto& [feature, label] :
             {std::pair{"touch", tr("toque")}, std::pair{"microphone", tr("microfone")},
              std::pair{"camera", tr("câmera")}}) {
            const QVariantMap status = features[QLatin1String(feature)].toMap();
            if (status["state"].toString() == QLatin1String("on")) active << label;
            // O que está em pausa volta sozinho, e parar também vale para isso.
            stoppable = stoppable || status["wanted"].toBool();
        }
        // Quem escolhe o nome é o aparelho, e algumas bandejas leem marcação nesta dica.
        QString name = device["name"].toString();
        name.remove('<');
        devices << device["id"].toString() << name;
        situations << (active.isEmpty()
                           ? tr("%1 conectado").arg(name)
                           : tr("%1 compartilha %2").arg(name, active.join(QLatin1String(", "))));
        sharing = sharing || !active.isEmpty();
        asking = asking || !session["approvals"].toList().isEmpty();
    }
    if (agent_.outdated()) situations << tr("abra para concluir a atualização");
    if (situations.isEmpty()) situations << tr("nenhum aparelho conectado");
    icon_.setToolTip(tr("MultiDisplay: %1").arg(situations.join(QLatin1String("; "))));
    offer(devices);
    stop_->setEnabled(sharing || stoppable || agent_.outdated());
    if (sharing != sharing_) {
        sharing_ = sharing;
        icon_.setIcon(icon(sharing));
    }
    // Uma pergunta que depende da pessoa traz a janela de volta, uma única vez.
    asking = asking || agent_.outdated();
    if (asking && !asked_) showWindow();
    asked_ = asking;
}
