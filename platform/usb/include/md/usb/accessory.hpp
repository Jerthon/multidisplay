// Protocolo Android Open Accessory e canal de bytes sobre as transferências em bloco do cabo.
#pragma once

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <vector>

#include "md/transport/channel.hpp"

namespace md {

// O que uma interface USB diz de si: classe, subclasse e protocolo.
struct UsbFace {
    std::uint8_t kind = 0;
    std::uint8_t subkind = 0;
    std::uint8_t protocol = 0;
    bool operator==(const UsbFace&) const = default;
};

// Quanto um periférico parece um celular. Maker é só a marca, que adaptadores de rede também podem
// ter; Certain é quem oferece a transferência de arquivos ou a depuração.
enum class PhoneEvidence : std::uint8_t { None, Maker, Certain };
[[nodiscard]] PhoneEvidence phoneEvidence(std::uint16_t vendor, std::span<const UsbFace> faces);

// Um aparelho USB aberto. Separado da libusb para que o protocolo seja testável sem cabo.
class UsbPort {
  public:
    static constexpr int kTimeout = 0;
    static constexpr int kGone = -1;
    static constexpr int kRefused = -2;

    UsbPort() = default;
    UsbPort(const UsbPort&) = delete;
    UsbPort& operator=(const UsbPort&) = delete;
    // Devolve o aparelho ao modo comum, para que arquivos voltem a funcionar pelo cabo.
    virtual ~UsbPort() = default;

    // Pedidos de controle do fabricante. Devolvem bytes transferidos, kRefused quando o aparelho
    // não conhece o pedido ou kGone quando ele não respondeu.
    virtual int controlIn(std::uint8_t request, std::span<std::uint8_t> data) = 0;
    virtual int controlOut(std::uint8_t request, std::uint16_t index, BytesView data) = 0;
    // Devolvem bytes transferidos, kTimeout ou kGone.
    virtual int bulkIn(std::span<std::uint8_t> data, Millis timeout) = 0;
    virtual int bulkOut(BytesView data, Millis timeout) = 0;
    [[nodiscard]] virtual std::size_t maxPacket() const = 0;
};

// Unsupported vale para sempre naquele aparelho; Failed pode ter sido só o cabo.
enum class SwitchResult { Switched, Unsupported, Failed };
// Pede ao aparelho que entre no modo acessório. Ele se desconecta e volta com outra identidade.
[[nodiscard]] SwitchResult requestAccessory(UsbPort& port);

// Canal ordenado sobre um aparelho já em modo acessório.
class UsbChannel final : public ByteChannel {
  public:
    // Tamanho máximo que o Android aceita por leitura do acessório.
    static constexpr std::size_t kTransfer = 16'384;
    // Quanto a escrita espera sem o aparelho aceitar nem um byte. Um aplicativo vivo está sempre
    // lendo; quando ele fecha ou desiste, o cabo não avisa. A sessão nota o silêncio bem antes.
    static constexpr Micros kPatience{8'000'000};

    explicit UsbChannel(std::unique_ptr<UsbPort> port, Micros patience = kPatience);
    ~UsbChannel() override;

    // Espera o aplicativo do aparelho começar a falar. O que chegar fica para o read() seguinte.
    [[nodiscard]] bool waitData(Micros limit);

    std::size_t read(std::span<std::uint8_t> out) override;
    bool write(BytesView data) override;
    void setReadDeadline(std::optional<Micros> deadline) override;
    void close() override { closed_ = true; }
    [[nodiscard]] bool closed() const override { return closed_; }

    // Verdadeiro quando o cabo foi retirado, o aparelho sumiu ou ninguém lê do outro lado.
    [[nodiscard]] bool lost() const { return lost_; }

  private:
    bool fill(std::optional<Micros> deadline);

    const std::unique_ptr<UsbPort> port_;
    const Micros patience_;
    std::mutex writing_;
    std::vector<std::uint8_t> buffer_;
    std::size_t begin_ = 0;
    std::size_t end_ = 0;
    std::atomic<Micros::rep> readDeadline_{0};
    std::atomic<bool> closed_{false};
    std::atomic<bool> lost_{false};
};

} // namespace md
