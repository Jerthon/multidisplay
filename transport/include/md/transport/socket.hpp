// Conexões TCP na rede local.
#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <thread>

#include "md/transport/channel.hpp"

namespace md {

// O soquete como o sistema o representa, sem trazer os cabeçalhos dele para quem usa este.
#ifdef _WIN32
using NativeSocket = std::uintptr_t;
#else
using NativeSocket = int;
#endif

// Endereço IP literal. Nomes não são aceitos para que nada dependa de DNS externo.
struct Endpoint {
    std::string address;
    std::uint16_t port = 0;

    [[nodiscard]] std::string toString() const;
    // Aceita "192.168.0.10:47800" e "[fd00::1]:47800".
    [[nodiscard]] static std::optional<Endpoint> parse(std::string_view text);
    friend bool operator==(const Endpoint&, const Endpoint&) = default;
};

// Verdadeiro para faixas privadas, de enlace local e de loopback. O produto nunca fala com a
// internet, então um QR Code que aponte para fora é recusado.
[[nodiscard]] bool isLocalAddress(const std::string& address);

// Conexão TCP aberta, dos dois lados.
class SocketChannel final : public ByteChannel {
  public:
    // Assume a posse do soquete, já conectado.
    explicit SocketChannel(NativeSocket socket);
    ~SocketChannel() override;

    std::size_t read(std::span<std::uint8_t> out) override;
    bool write(BytesView data) override;
    void setReadDeadline(std::optional<Micros> deadline) override;
    void close() override;
    [[nodiscard]] bool closed() const override { return closed_; }

    // Endereço da interface por onde esta conexão sai. A mídia fica presa a ela.
    [[nodiscard]] std::string localAddress() const;

    [[nodiscard]] static std::unique_ptr<SocketChannel> connect(const Endpoint& remote,
                                                                Micros timeout);

  private:
    struct Native; // o soquete e o aviso que interrompe as esperas

    std::atomic<bool> closed_{false};
    std::atomic<Micros::rep> readDeadline_{0};
    const std::unique_ptr<Native> native_;
};

// Aceita conexões em um endereço específico, nunca em todas as interfaces.
class TcpListener {
  public:
    using Handler = std::function<void(std::unique_ptr<ByteChannel>, const std::string& peer)>;

    // `interface` limita também a placa de entrada; vazio aceita qualquer caminho até o endereço.
    [[nodiscard]] static std::unique_ptr<TcpListener>
    open(const Endpoint& local, const std::string& adapter, Handler handler);
    ~TcpListener();
    TcpListener(const TcpListener&) = delete;
    TcpListener& operator=(const TcpListener&) = delete;

    [[nodiscard]] const Endpoint& endpoint() const { return endpoint_; }

  private:
    struct Native;
    TcpListener(std::unique_ptr<Native> native, Endpoint endpoint, Handler handler);
    void run();

    const std::unique_ptr<Native> native_;
    const Endpoint endpoint_;
    const Handler handler_;
    std::thread thread_; // por último: usa os anteriores
};

} // namespace md
