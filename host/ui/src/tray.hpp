// Ícone na bandeja: indicador permanente dos sensores em uso e atalho para parar tudo.
#pragma once

#include <QList>
#include <QMenu>
#include <QObject>
#include <QStringList>
#include <QSystemTrayIcon>

class AgentClient;
class QQuickWindow;

class Tray final : public QObject {
    Q_OBJECT

  public:
    Tray(AgentClient& agent, QQuickWindow& window);

    void showWindow();

  private:
    void refresh();
    // Uma opção para desconectar cada aparelho. `devices` tem a chave e o nome de cada um, em pares.
    void offer(const QStringList& devices);
    [[nodiscard]] static QIcon icon(bool sharing);

    AgentClient& agent_;
    QQuickWindow& window_;
    QMenu menu_;
    QSystemTrayIcon icon_;
    QAction* stop_ = nullptr;
    QAction* separator_ = nullptr;
    QList<QAction*> disconnect_;
    QStringList offered_;
    bool asked_ = false;
    bool sharing_ = false;
};
