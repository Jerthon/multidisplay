#include "agent_client.hpp"

#include <QCoreApplication>
#include <QFileInfo>
#include <QJSEngine>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QThread>
#include <cstdint>

#include "md/agent/ipc.hpp"

namespace {

constexpr int kRetryMs = 300;
// O agente pode esperar a pessoa desbloquear o cofre de senhas; por isso o prazo é folgado.
constexpr int kAttemptsBeforeWarning = 30;
// O agente abre o canal logo ao começar. Ausente por tantas tentativas seguidas, ele caiu.
constexpr int kAttemptsPerLaunch = 10;
// Dois segundos, com a janela já fechada: ninguém espera por eles.
constexpr int kQuitAttempts = 40;
constexpr unsigned long kQuitPauseMs = 50;

} // namespace

AgentClient::AgentClient(QObject* parent) : QObject(parent) {
    retry_.setInterval(kRetryMs);
    retry_.setSingleShot(true);
    connect(&retry_, &QTimer::timeout, this, &AgentClient::connectToAgent);
    connect(&socket_, &QLocalSocket::readyRead, this, &AgentClient::receive);
    connect(&socket_, &QLocalSocket::connected, this, [this] {
        // Um programa de outra conta poderia ter aberto um canal com o mesmo nome.
        if (!md::ipc::servedByThisAccount(static_cast<std::intptr_t>(socket_.socketDescriptor()))) {
            return socket_.abort();
        }
        attempts_ = 0;
        buffer_.clear();
        // Esta interface mostra os indicadores; sem ela, o agente para de compartilhar.
        call(QStringLiteral("subscribe"), {{"indicator", true}});
    });
    connect(&socket_, &QLocalSocket::stateChanged, this, [this](QLocalSocket::LocalSocketState s) {
        if (s != QLocalSocket::UnconnectedState) return;
        pending_.clear();
        if (!state_.isEmpty() || outdated_) {
            state_.clear();
            outdated_ = false;
            emit stateChanged();
        }
        retry_.start();
    });
    // O arquivo do canal sobrevive a um agente que caiu; a recusa também pede um agente novo. Se já
    // houver um abrindo, a trava dele encerra o segundo.
    connect(&socket_, &QLocalSocket::errorOccurred, this, [this](QLocalSocket::LocalSocketError e) {
        const bool absent =
            e == QLocalSocket::ServerNotFoundError || e == QLocalSocket::ConnectionRefusedError;
        if (absent && !missing_ && attempts_ % kAttemptsPerLaunch == 1) launch();
    });
    connectToAgent();
}

AgentClient::~AgentClient() {
    // O fim da ligação chamaria de volta este objeto, já desfeito pela metade.
    socket_.disconnect(this);
    // O último pedido costuma ser "quit", e o programa sai sem voltar a atender o canal.
    socket_.flush();
}

void AgentClient::quitAgent() {
    socket_.disconnect(this);
    // Quem abre a janela e a fecha em seguida encontra o agente ainda subindo. Sem esperar por ele,
    // o pedido se perderia, e o agente ficaria no ar sem nenhum indicador.
    for (int i = 0; i < kQuitAttempts && socket_.state() != QLocalSocket::ConnectedState; ++i) {
        if (i > 0) QThread::msleep(kQuitPauseMs);
        socket_.connectToServer(QString::fromStdString(md::ipc::agentAddress()));
    }
    call(QStringLiteral("quit"));
}

void AgentClient::connectToAgent() {
    if (++attempts_ == kAttemptsBeforeWarning) {
        missing_ = true;
        emit missingChanged();
    }
    socket_.connectToServer(QString::fromStdString(md::ipc::agentAddress()));
}

void AgentClient::launch() {
    const QString name = QStringLiteral("multidisplay-agent") + QStringLiteral(MD_PROGRAM_SUFFIX);
    const QString beside = QCoreApplication::applicationDirPath() + '/' + name;
    // Independente da interface: fechar a janela não derruba a sessão.
    QProcess::startDetached(QFileInfo::exists(beside) ? beside : name, {});
}

void AgentClient::restart() {
    attempts_ = 0;
    missing_ = false;
    emit missingChanged();
    if (socket_.state() == QLocalSocket::UnconnectedState) connectToAgent();
}

void AgentClient::call(const QString& command, const QVariantMap& arguments, const QJSValue& done) {
    if (socket_.state() != QLocalSocket::ConnectedState) return;
    QJsonObject request = QJsonObject::fromVariantMap(arguments);
    request["id"] = nextId_;
    request["command"] = command;
    if (done.isCallable()) pending_[nextId_] = done;
    ++nextId_;
    const QByteArray text = QJsonDocument(request).toJson(QJsonDocument::Compact);
    const std::string data =
        md::ipc::frame({text.constData(), static_cast<std::size_t>(text.size())});
    socket_.write(data.data(), static_cast<qint64>(data.size()));
}

void AgentClient::receive() {
    const QByteArray data = socket_.readAll();
    buffer_.append(data.constData(), static_cast<std::size_t>(data.size()));
    bool valid = true;
    while (const auto message = md::ipc::unframe(buffer_, valid)) handle(*message);
    if (!valid) socket_.abort();
}

void AgentClient::handle(const std::string& message) {
    const QJsonObject root = QJsonDocument::fromJson(QByteArray::fromStdString(message)).object();
    const QString event = root["event"].toString();
    if (event == "level") {
        levels_[root["device"].toString()] = root["level"].toDouble();
        emit levelsChanged();
        return;
    }
    const QJsonObject result = root["result"].toObject();
    // Até a versão 0.1, o agente atendia um aparelho só e o descrevia em "session".
    const bool several = result.contains("sessions");
    // A resposta de "subscribe" traz o primeiro estado.
    const QJsonObject state = event == "state"                        ? root["state"].toObject()
                              : several || result.contains("session") ? result
                                                                      : QJsonObject{};
    if (!state.isEmpty()) {
        // Depois de uma atualização, o agente antigo ainda pode estar no ar. Sem sessão em
        // andamento, ele dá lugar ao novo. Uma vez só, para nunca ficarem se trocando.
        const bool old = !state.contains("sessions");
        const bool idle = old ? state["session"]["phase"].toString() == "idle"
                              : state["sessions"].toArray().isEmpty();
        if (idle && !replaced_ && state["version"].toString() != QLatin1String(MD_VERSION)) {
            replaced_ = true;
            call(QStringLiteral("quit"));
            return;
        }
        outdated_ = old;
        state_ = old ? QVariantMap{} : state.toVariantMap();
        if (missing_) {
            missing_ = false;
            emit missingChanged();
        }
        emit stateChanged();
        return;
    }
    const auto waiting = pending_.extract(root["id"].toInt());
    if (!root["ok"].toBool()) {
        emit failed(root["error"].toString());
    } else if (!waiting.empty()) {
        QJSEngine* engine = qjsEngine(this);
        if (engine != nullptr)
            waiting.mapped().call({engine->toScriptValue(root["result"].toVariant())});
    }
}
