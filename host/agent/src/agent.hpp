// Agente do usuário: reúne motor, rede, cabo e integração com o sistema, e atende as interfaces.
#pragma once

#include <atomic>
#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include <nlohmann/json_fwd.hpp>

#include "devices.hpp"
#include "md/agent/ipc.hpp"
#include "md/core/executor.hpp"
#include "md/host/engine.hpp"
#include "md/system/computer.hpp"
#include "md/system/network.hpp"
#include "md/system/session_watch.hpp"
#include "md/system/test_tone.hpp"
#include "md/usb/usb_host.hpp"
#include "storage.hpp"

namespace md {

class Agent {
  public:
    // Porta fixa, para que uma regra de firewall possa ser escrita para ela.
    static constexpr std::uint16_t kPort = 47'800;

    // `quit` é chamado quando uma interface pede para encerrar.
    Agent(std::unique_ptr<ipc::Server>& server, std::function<void()> quit);
    ~Agent();
    Agent(const Agent&) = delete;
    Agent& operator=(const Agent&) = delete;

    // Pedido vindo do canal local, em qualquer thread.
    void handle(ipc::Server::ClientId client, std::string message);

  private:
    [[nodiscard]] Identity loadIdentity();
    [[nodiscard]] HostSettings loadSettings(const Fingerprint& id) const;
    void execute(ipc::Server::ClientId client, const std::string& message);
    [[nodiscard]] nlohmann::json run(const std::string& command, const nlohmann::json& arguments);
    [[nodiscard]] std::vector<DeviceRow> devices() const;
    [[nodiscard]] DeviceRow choose(const nlohmann::json& arguments,
                                   const std::function<bool(const DeviceRow&)>& serves) const;
    [[nodiscard]] std::shared_ptr<HostSession> sessionFor(const nlohmann::json& arguments) const;
    void connect(const nlohmann::json& arguments);
    void cancel(const nlohmann::json& arguments);
    void arrange(const nlohmann::json& arguments);
    void changeSettings(const nlohmann::json& arguments);
    void answerLater(ipc::Server::ClientId client, const nlohmann::json& id,
                     std::function<nlohmann::json()> work);
    void reply(ipc::Server::ClientId client, const nlohmann::json& message);

    void cableChanged(const std::vector<CableDevice>& devices);
    void rememberCables();
    void applyCable();
    void watchNetwork();
    void applyNetwork();
    void announce();
    void stopAnnouncing();
    void presenceChanged(Presence presence);
    void engineChanged(const HostSnapshot& snapshot);
    void publish();
    void publishLevel();
    void updateWatched();
    void allowCommand(Feature feature);
    [[nodiscard]] nlohmann::json state() const;

    std::unique_ptr<ipc::Server>& server_;
    const std::function<void()> quit_;
    Storage storage_;
    bool ephemeral_ = false; // sem cofre, a identidade vale só até o agente fechar
    Computer computer_;

    // Último retrato do motor e do cabo, escrito pelas threads deles.
    mutable std::mutex snapshotMutex_;
    std::condition_variable snapshotChanged_;
    HostSnapshot snapshot_;
    std::vector<CableDevice> cable_;
    std::vector<CableDevice> recalled_; // no cabo, esperam o desbloqueio para voltar
    std::atomic<bool> publishing_{false};
    std::atomic<Presence> presence_{Presence::Here};

    std::unique_ptr<HostEngine> engine_;

    // Só o executor do agente usa o que vem abaixo.
    std::vector<LanInterface> interfaces_;
    std::optional<LanInterface> network_;
    std::unique_ptr<TcpListener> listener_;
    std::unique_ptr<ServiceAnnouncement> announcement_;
    Executor::TimerId announcementTimer_ = 0;
    bool watched_ = true;    // como o motor começa
    bool commanded_ = false; // alguém ligou um sensor pela linha de comando, sem janela aberta
    std::optional<Micros> lastWatched_;
    std::unique_ptr<TestTone> tone_;
    Executor::TimerId toneTimer_ = 0;

    std::unique_ptr<UsbHost> usb_;
    std::unique_ptr<SessionWatch> watch_;
    ThreadExecutor slow_{"consultas"}; // diagnóstico e relatórios, que podem demorar
    ThreadExecutor executor_{"agente"};
};

} // namespace md
