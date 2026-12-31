// O que basta do protocolo EI para tocar em uma tela: apresentar-se, achar a região dela, mandar
// contatos e confirmar que foram lidos. A libei faz isso, mas dá a cada contato um número inédito, e no
// KDE eles precisam se repetir (decisão 0015).
#pragma once

#include <cstdint>
#include <deque>
#include <optional>
#include <string>

#include "md/core/bytes.hpp"
#include "md/core/types.hpp"
#include "md/linux/portal.hpp"

namespace md {

class EiChannel {
  public:
    EiChannel(UniqueFd socket, std::string mappingId);
    // Manda o que faltava e se despede.
    ~EiChannel();

    [[nodiscard]] int descriptor() const { return socket_.get(); }
    // Trata o que o ambiente mandou. Falso quando o canal acabou.
    [[nodiscard]] bool receive();
    // Manda o que se acumulou. Falso se ainda sobrou, porque o ambiente parou de ler.
    bool send();

    // O ambiente aceita contatos, mesmo que a nossa tela não exista mais.
    [[nodiscard]] bool ready() const { return device_.ready; }
    // Região da nossa tela, enquanto ele aceitar contatos nela.
    [[nodiscard]] std::optional<RectF> region() const;

    // Posições na área de trabalho. Sem um dispositivo pronto, nada é mandado.
    void down(std::uint32_t finger, PointF position);
    void motion(std::uint32_t finger, PointF position);
    void up(std::uint32_t finger);
    void cancel(std::uint32_t finger);
    // O ambiente só entrega os contatos depois disto. Sem nenhum desde o último, nada é mandado.
    void frame();

    // Fecha o quadro e pede ao ambiente que confirme a leitura de tudo o que veio antes. Devolve o
    // número do pedido.
    std::uint64_t ask();
    [[nodiscard]] std::uint64_t nextReceipt() const { return receipt_ + 1; }
    [[nodiscard]] std::uint64_t answered() const { return answered_; }
    // Quantas vezes o ambiente trocou ou tirou o dispositivo, o que ele faz a cada mudança nas telas.
    // O que não tinha sido confirmado até ali se perdeu, e não será.
    [[nodiscard]] std::uint32_t losses() const { return losses_; }

  private:
    struct Device {
        std::uint64_t id = 0;
        std::uint64_t touchscreen = 0;
        std::string mapping; // a quem pertence a próxima região anunciada
        std::optional<RectF> region;
        bool ready = false;
        std::optional<std::uint32_t> framed; // o que o quadro aberto já tem
    };

    [[nodiscard]] bool digest();
    [[nodiscard]] bool handle(std::uint64_t object, std::uint32_t event, ByteReader& data);
    void introduce();
    void onSeat(std::uint32_t event, ByteReader& data);
    void onArriving(std::uint32_t event, ByteReader& data);
    void onDevice(std::uint32_t event, ByteReader& data);
    template <class... Values>
    void post(std::uint64_t object, std::uint32_t request, const Values&... values);
    template <class... Values>
    void touch(std::uint32_t request, const Values&... values);

    UniqueFd socket_;
    const std::string mappingId_;
    Bytes incoming_;
    std::deque<Bytes> outgoing_;
    std::uint64_t connection_ = 0;
    std::uint64_t seat_ = 0;
    std::uint64_t touchCapability_ = 0;
    std::uint32_t serial_ = 0;
    std::uint32_t sequence_ = 0;
    Device arriving_; // ainda sendo descrito
    Device device_;
    std::uint64_t receipt_ = 0; // última confirmação pedida
    std::uint64_t answered_ = 0;
    std::uint64_t void_ = 0; // até este pedido, a resposta não prova mais nada
    std::uint32_t losses_ = 0;
};

} // namespace md
