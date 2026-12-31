// Motor do Host: identidade, vínculos, pareamento e as sessões, uma por aparelho, sem nada específico
// de sistema operacional nem de interface.
#pragma once

#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "md/core/executor.hpp"
#include "md/host/session.hpp"
#include "md/host/settings.hpp"
#include "md/transport/link.hpp"
#include "md/transport/trust_store.hpp"

namespace md {

// Um canal recém-aberto e o que se sabe dele.
struct Connection {
    std::unique_ptr<ByteChannel> channel;
    RouteKind route = RouteKind::Lan;
    std::string localAddress{}; // os endereços só existem na rede local
    std::string peerAddress{};
    std::string origin{}; // a porta do cabo; vazia na rede
    bool invited = false; // alguém pediu esta conexão no computador: um aparelho novo pode parear
};

// Pareamento em andamento.
struct PairingView {
    bool open = false;
    std::string uri; // conteúdo do QR Code
    Micros expires{0};
    bool asking = false; // um aparelho aguarda a resposta da pessoa
    std::string origin;  // por onde ele chegou
    std::string name;
    std::string code; // vazio quando o QR Code já provou a identidade
};

// Aparelho pareado com o aplicativo aberto na rede local.
struct NearbyDevice {
    std::string deviceId;
    std::string name;
    bool invited = false; // já foi chamado, e a conexão dele está a caminho
};

// Tudo o que a interface precisa mostrar.
struct HostSnapshot {
    // Os aparelhos que se conectaram desde que o programa abriu, pela ordem dos números.
    std::vector<SessionSnapshot> sessions;
    std::vector<NearbyDevice> nearby;
    PairingView pairing;
    // Por que a última tentativa de cada porta não virou sessão. A chave vazia é a rede.
    std::map<std::string, Reason> failures;
};
[[nodiscard]] std::string toJson(const HostSnapshot& snapshot, Micros now);

class HostEngine final {
  public:
    // O que o agente entrega: a identidade já aberta, os vínculos e as preferências.
    struct Config {
        Identity identity;
        std::string trustedJson;
        TrustStore::Save saveTrusted;
        HostSettings settings;
        // O ambiente em que ficam a tela e os dispositivos do aparelho de cada número.
        std::function<std::shared_ptr<HostPlatform>(std::int32_t number)> platform;
        // Chamados no executor do motor.
        std::function<void(const HostSettings&)> saveSettings;
        std::function<void(const HostSnapshot&)> changed;
        // O vínculo com o aparelho deste número acabou, e nada sobre ele deve restar.
        std::function<void(std::int32_t number)> forgotten;
    };

    explicit HostEngine(Config config);
    HostEngine(const HostEngine&) = delete;
    HostEngine& operator=(const HostEngine&) = delete;
    ~HostEngine();

    // Recebe um canal. A apresentação roda em thread própria.
    void accept(Connection connection);
    // Dispensa quem chegou por esta porta e não virou sessão, e esquece por que a última tentativa
    // falhou. A porta vazia é a rede.
    void cancel(const std::string& origin);
    // Chama um aparelho que está por perto.
    void invite(const Fingerprint& device);

    // Intenções da pessoa no computador. Podem vir de qualquer thread.
    void openPairing(const Endpoint& address);
    void closePairing();
    void answerPairing(bool accepted);
    // O que é de um aparelho só. Nulo se ele não se conectou desde que o programa abriu.
    [[nodiscard]] std::shared_ptr<HostSession> session(const Fingerprint& device) const;
    void stopSharing();                       // em todos os aparelhos
    void askAgain(const Fingerprint& device); // retira a permissão do toque
    void forget(const Fingerprint& device);
    // Aplica uma alteração às preferências gerais e as grava.
    void updateSettings(const std::function<void(HostSettings&)>& change);
    [[nodiscard]] HostSettings settings() const;
    [[nodiscard]] std::vector<TrustedPeer> trustedDevices() const;
    [[nodiscard]] const Fingerprint& fingerprint() const { return identity_.fingerprint(); }

    // Bloqueado, o computador mantém as sessões, com toque, microfone e câmera em pausa. Se outra
    // pessoa o assume ou se ele vai dormir, elas terminam, e os aparelhos podem voltar sozinhos.
    void setPresence(Presence presence);
    // Há uma interface aberta mostrando o que está ligado. Sem ela, toque, microfone e câmera ficam
    // em pausa.
    void setWatched(bool watched);

  private:
    // Uma conexão em apresentação, que roda em thread própria.
    class Greeter;
    using GreeterPtr = std::shared_ptr<Greeter>;
    struct Question {
        GreeterPtr asker;
        std::string name;
        std::string code;
        std::function<void(bool)> answer;
    };

    void greet(const GreeterPtr& greeter, Connection& connection);
    void stand(const GreeterPtr& greeter, Greeting& greeting);
    void leave(const Fingerprint& device, const GreeterPtr& greeter);
    void dismissNearby(const Fingerprint& device);
    void adopt(const std::shared_ptr<Arrival>& arrival);
    void fail(const GreeterPtr& greeter, Reason reason);
    [[nodiscard]] std::shared_ptr<HostSession> sessionOf(const Fingerprint& device);
    [[nodiscard]] std::int32_t numberOf(const Fingerprint& device);
    [[nodiscard]] std::vector<std::shared_ptr<HostSession>> sessions() const;
    void erase(const Fingerprint& device);
    void sessionChanged(const Fingerprint& device, const SessionSnapshot& changed);

    void closeWindow();
    void hideWindow();
    void ask(Question question);
    void dismiss(const GreeterPtr& asker);
    void refuseQuestions(bool wired); // com `wired`, também as que vieram pelo cabo
    void showQuestion();
    void hideQuestion();
    void publish();
    void post(std::function<void()> task) { executor_.post(std::move(task)); }

    const Identity identity_;
    const std::unique_ptr<HostCommon> common_;
    const std::function<std::shared_ptr<HostPlatform>(std::int32_t)> platform_;
    const std::function<void(const HostSettings&)> saveSettings_;
    const std::function<void(const HostSnapshot&)> changed_;
    const std::function<void(std::int32_t)> forgotten_;
    PairingWindow window_{SteadyClock::instance()}; // da rede; no cabo, cada conexão tem a sua

    std::mutex greetersMutex_;
    std::vector<GreeterPtr> greeters_;
    bool closing_ = false;

    mutable std::mutex sessionsMutex_; // só o executor altera
    std::map<Fingerprint, std::shared_ptr<HostSession>> sessions_;

    // Daqui em diante, tudo pertence ao executor.
    HostSnapshot snapshot_;
    std::map<Fingerprint, GreeterPtr> nearby_;
    std::deque<Question> questions_; // na tela, só a primeira
    Micros nextQuestion_{0};         // antes disto, nenhuma outra aparece
    bool watched_ = true;
    Presence presence_ = Presence::Here;
    Executor::TimerId pairingTimer_ = 0;
    Executor::TimerId questionTimer_ = 0;

    // Último membro: para de executar tarefas antes de qualquer outro ser destruído.
    ThreadExecutor executor_{"host"};
};

} // namespace md
