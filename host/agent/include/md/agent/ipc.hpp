// Canal local entre o agente e suas interfaces: mensagens JSON precedidas do tamanho em 32 bits
// little-endian, por um soquete Unix ou, no Windows, por um pipe nomeado.
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace md::ipc {

inline constexpr std::size_t kMaxMessage = std::size_t{64} * 1024;

// Onde o agente desta conta atende. Vazio quando a sessão não oferece um lugar privado para isso.
[[nodiscard]] std::string agentAddress();
// Onde a janela aberta atende a uma segunda, que só a traz para a frente.
[[nodiscard]] std::string interfaceAddress();
// Falso quando esses lugares não pertencem só a esta conta.
[[nodiscard]] bool prepareAddresses();
// Confere quem atende do outro lado de uma conexão já aberta.
[[nodiscard]] bool servedByThisAccount(std::intptr_t connection);

[[nodiscard]] std::string frame(std::string_view message);
// Retira de `buffer` a próxima mensagem completa. `valid` vira falso se o tamanho for abusivo.
[[nodiscard]] std::optional<std::string> unframe(std::string& buffer, bool& valid);

// Atende somente processos da mesma conta.
class Server {
  public:
    using ClientId = std::uint64_t;
    using Handler = std::function<void(ClientId, std::string message)>;

    // Nulo quando já existe um agente em execução ou o canal não pode ser aberto.
    [[nodiscard]] static std::unique_ptr<Server> open(Handler handler);
    ~Server();
    Server(const Server&) = delete;
    Server& operator=(const Server&) = delete;

    // Qualquer thread. Um cliente que não lê é desconectado em vez de acumular memória.
    void send(ClientId client, std::string_view message);
    // `indicator` diz que esta interface mostra à pessoa o que está sendo compartilhado.
    void subscribe(ClientId client, bool indicator = false);
    void broadcast(std::string_view message);
    [[nodiscard]] bool hasSubscribers();
    [[nodiscard]] bool hasIndicator();

  private:
    struct Impl;
    explicit Server(std::unique_ptr<Impl> impl);
    const std::unique_ptr<Impl> impl_;
};

// Conexão simples e bloqueante, usada pela linha de comando.
class Client {
  public:
    [[nodiscard]] static std::unique_ptr<Client> connect();
    ~Client();
    Client(const Client&) = delete;
    Client& operator=(const Client&) = delete;

    [[nodiscard]] bool send(std::string_view message);
    [[nodiscard]] std::optional<std::string> receive();

  private:
    struct Impl;
    explicit Client(std::unique_ptr<Impl> impl);
    const std::unique_ptr<Impl> impl_;
};

} // namespace md::ipc
