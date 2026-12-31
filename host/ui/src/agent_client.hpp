// Ligação da interface com o agente. Expõe o estado ao QML e transmite pedidos; nenhuma decisão de
// sessão é tomada aqui.
#pragma once

#include <QJSValue>
#include <QLocalSocket>
#include <QObject>
#include <QTimer>
#include <QVariantMap>
#include <map>
#include <string>

#include <qqmlregistration.h>

class AgentClient final : public QObject {
    Q_OBJECT
    QML_NAMED_ELEMENT(Agent)
    QML_SINGLETON
    Q_PROPERTY(bool ready READ ready NOTIFY stateChanged)
    Q_PROPERTY(QVariantMap state READ state NOTIFY stateChanged)
    // O volume da voz captada em cada aparelho, pela chave dele.
    Q_PROPERTY(QVariantMap levels READ levels NOTIFY levelsChanged)
    // Preenchido quando o agente não responde, para a janela explicar o que fazer.
    Q_PROPERTY(bool missing READ missing NOTIFY missingChanged)
    // O agente no ar é de antes de uma atualização, não pode sair sozinho e esta janela não o entende.
    Q_PROPERTY(bool outdated READ outdated NOTIFY stateChanged)

  public:
    explicit AgentClient(QObject* parent = nullptr);
    ~AgentClient() override;

    [[nodiscard]] bool ready() const { return !state_.isEmpty(); }
    [[nodiscard]] const QVariantMap& state() const { return state_; }
    [[nodiscard]] const QVariantMap& levels() const { return levels_; }
    [[nodiscard]] bool missing() const { return missing_; }
    [[nodiscard]] bool outdated() const { return outdated_; }

    // `done` recebe o resultado. Sem ela, um erro aparece por `failed`.
    Q_INVOKABLE void call(const QString& command, const QVariantMap& arguments = {},
                          const QJSValue& done = {});
    Q_INVOKABLE void restart();
    // Encerra o agente quando a interface está saindo. Depois disto, este objeto não serve mais.
    void quitAgent();

  signals:
    void stateChanged();
    void levelsChanged();
    void missingChanged();
    void failed(const QString& message);

  private:
    void connectToAgent();
    void launch();
    void receive();
    void handle(const std::string& message);

    QLocalSocket socket_;
    QTimer retry_;
    std::string buffer_;
    QVariantMap state_;
    std::map<int, QJSValue> pending_;
    QVariantMap levels_;
    int nextId_ = 1;
    int attempts_ = 0;
    bool missing_ = false;
    bool outdated_ = false;
    bool replaced_ = false; // um agente de outra versão já foi trocado
};
