// Toque: captura normalizada no aparelho e entrega validada no computador.
#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <deque>
#include <functional>
#include <optional>
#include <span>
#include <vector>

#include "md/core/bytes.hpp"
#include "md/core/clock.hpp"
#include "md/core/types.hpp"
#include "md/core/viewport.hpp"

namespace md {

// Cancel solta o dedo sem que a janela o entenda como um toque.
enum class TouchPhase : std::uint8_t { Down, Move, Up, Cancel };

// Contato lido da tela do aparelho, em pixels da superfície que exibe a imagem.
struct TouchSample {
    std::int32_t pointerId = 0;
    TouchPhase phase = TouchPhase::Down;
    PointF position;
};

// Contato no fio. `epoch` distingue dois gestos que reutilizam o mesmo dedo, para que um
// movimento atrasado do primeiro não mexa no segundo.
struct TouchContact {
    std::uint8_t id = 0;
    TouchPhase phase = TouchPhase::Down;
    std::uint16_t epoch = 0;
    std::uint16_t x = 0;
    std::uint16_t y = 0;
};

inline constexpr std::size_t kMaxContacts = 10;

// Mudanças de contatos ocorridas no mesmo instante.
struct TouchFrame {
    std::uint32_t layout = 0;
    std::uint32_t sequence = 0;
    std::uint64_t timestampUs = 0;
    std::vector<TouchContact> contacts;

    // Só movimentos podem se perder; início e fim precisam chegar.
    [[nodiscard]] bool droppable() const;
};

[[nodiscard]] Bytes encodeTouch(const TouchFrame& frame);
[[nodiscard]] std::optional<TouchFrame> decodeTouch(BytesView data);

// Lado do aparelho: transforma toques na superfície em quadros para o Host.
class TouchEncoder {
  public:
    // Troca a geometria. Contatos em curso são abandonados: o layout antigo já não vale.
    void setLayout(std::uint32_t layout, const Viewport& viewport);

    // Processa as mudanças de um instante. Vazio quando nenhuma pertence à imagem.
    [[nodiscard]] std::optional<TouchFrame> encode(std::span<const TouchSample> samples,
                                                   std::uint64_t timestampUs);
    // Quadro que cancela tudo o que está pressionado. Vazio se nada estiver.
    [[nodiscard]] std::optional<TouchFrame> cancelAll(std::uint64_t timestampUs);

  private:
    // Um dedo no vidro. A época separa dois toques seguidos que usam o mesmo lugar da lista.
    struct Slot {
        bool active = false;
        std::int32_t pointerId = 0;
        std::uint16_t epoch = 0;
        std::uint16_t x = 0;
        std::uint16_t y = 0;
    };

    [[nodiscard]] Slot* findSlot(std::int32_t pointerId);
    [[nodiscard]] TouchContact contactOf(const Slot& slot, TouchPhase phase) const;

    std::array<Slot, kMaxContacts> slots_{};
    Viewport viewport_;
    std::uint32_t layout_ = 0;
    std::uint32_t sequence_ = 0;
};

// Destino final do toque: o adaptador de entrada do sistema operacional.
class TouchInjector {
  public:
    TouchInjector() = default;
    TouchInjector(const TouchInjector&) = delete;
    TouchInjector& operator=(const TouchInjector&) = delete;
    virtual ~TouchInjector() = default;

    // Posição normalizada dentro da saída autorizada.
    virtual void down(std::uint8_t id, PointF position) = 0;
    virtual void move(std::uint8_t id, PointF position) = 0;
    virtual void up(std::uint8_t id) = 0;
    virtual void cancel(std::uint8_t id) = 0;
    // Fecha um conjunto de mudanças simultâneas.
    virtual void frame() = 0;
    // Falso enquanto o sistema não puder receber essa mudança sem perdê-la: ela espera, e quem vem
    // atrás também. O movimento não pergunta.
    [[nodiscard]] virtual bool ready(TouchPhase /*next*/) const { return true; }
};

// Lado do Host: valida cada quadro e garante que nenhum contato fique preso.
class TouchReceiver {
  public:
    explicit TouchReceiver(TouchInjector& injector) : injector_(injector) {}

    // Aceita eventos somente do layout informado. Trocar o layout cancela os contatos.
    void setLayout(std::uint32_t layout);
    // Porta de autorização. Fechá-la cancela os contatos imediatamente.
    void setEnabled(bool enabled);
    void cancelAll();

    // Falso quando os dados violam o formato. Quadros antigos são ignorados sem erro.
    [[nodiscard]] bool receive(BytesView data, Micros now);
    // Entrega os toques que esperavam o sistema, na ordem em que vieram.
    // Devolve quando chamar de novo, se ainda restar algum.
    std::optional<Micros> deliver(Micros now);

    [[nodiscard]] std::size_t activeContacts() const;
    [[nodiscard]] std::uint64_t delivered() const { return delivered_; }

  private:
    // Um dedo apertado no computador e o último dado aceito dele.
    struct Contact {
        bool active = false;
        std::uint16_t epoch = 0;
        std::uint32_t lastSequence = 0;
        std::uint16_t x = 0;
        std::uint16_t y = 0;
    };

    [[nodiscard]] bool accepted(const TouchFrame& frame) const;
    void inject(const TouchFrame& frame);
    bool apply(const TouchContact& contact, std::uint32_t sequence);

    TouchInjector& injector_;
    std::deque<TouchFrame> waiting_;
    std::array<Contact, kMaxContacts> contacts_{};
    std::uint32_t layout_ = 0;
    bool enabled_ = false;
    // Lido pela tela de diagnóstico em outra thread.
    std::atomic<std::uint64_t> delivered_{0};
};

} // namespace md
