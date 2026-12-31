// Tela virtual do Linux: portal, captura, toque e posicionamento atrás de um único objeto.
#pragma once

#include <atomic>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <optional>
#include <utility>

#include "md/core/executor.hpp"
#include "md/host/desk.hpp"
#include "md/host/platform.hpp"
#include "md/linux/video.hpp"

namespace md {

// Um pedido ao portal por vez. Só na fila da área de trabalho.
class PortalLine {
  public:
    // `ask` roda agora ou quando chegar a vez, e devolve falso se o pedido perdeu o sentido.
    void enter(std::function<bool()> ask) {
        waiting_.push_back(std::move(ask));
        if (!busy_) next();
    }
    // O pedido em andamento foi respondido ou retirado.
    void next() {
        busy_ = false;
        while (!busy_ && !waiting_.empty()) {
            const std::function<bool()> ask = std::move(waiting_.front());
            waiting_.pop_front();
            busy_ = ask();
        }
    }

  private:
    std::deque<std::function<bool()>> waiting_;
    bool busy_ = false;
};

// O que as telas de todos os aparelhos dividem.
struct ScreenCommon {
    explicit ScreenCommon(layout::Environment environment, std::optional<VideoCodec> encoder)
        : codec(std::move(encoder)), desk(std::move(environment)) {}

    const std::optional<VideoCodec> codec;
    // Consultado também quando a pessoa responde, pois pode mudar nesse meio-tempo.
    std::atomic<bool> remember{false};
    Desk desk;
    // As janelas de autorização do sistema são todas iguais e não dizem de qual aparelho são. Uma de
    // cada vez, a pessoa sabe a quem responde.
    PortalLine questions;
    // Quem já foi autorizado não espera pela resposta de outro. Só não pode nascer junto com outro: o
    // portal do KDE daria o mesmo nome às duas telas, e nenhuma seria posta no lugar.
    PortalLine remembered;
    // Executa em ordem tudo o que pode demorar. Assim uma saída antiga sempre some antes de a próxima
    // surgir, e quem chama nunca espera pelo compositor. Último membro: suas tarefas usam os outros.
    ThreadExecutor desktop{"desktop"};
};

class LinuxScreen final : public VirtualScreen {
  public:
    // `number` é o do aparelho.
    LinuxScreen(ScreenCommon& common, std::int32_t number, bool withTouch, Events events);
    ~LinuxScreen() override;

    void start(const ScreenStream& stream) override;
    void stop() override;
    void setVideo(Size video, std::int32_t fps) override;
    void setBitrate(std::uint32_t bps) override;
    void requestKeyframe() override;
    [[nodiscard]] double encodeLoad() const override;
    [[nodiscard]] TouchInjector* touch() override;
    void arrange(const Placement& placement) override;
    [[nodiscard]] std::optional<Placement> placement() override;

  private:
    struct Work;
    std::shared_ptr<Work> work_;
};

} // namespace md
