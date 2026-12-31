// Tela de um aparelho no macOS: tela virtual, captura, toque e lugar atrás de um único objeto.
#pragma once

#include <atomic>
#include <cstdint>
#include <memory>
#include <optional>
#include <utility>

#include "layout.hpp"
#include "md/core/clock.hpp"
#include "md/core/executor.hpp"
#include "md/host/desk.hpp"
#include "md/host/platform.hpp"
#include "md/macos/h264_encoder.hpp"

namespace md {

// O que as telas de todos os aparelhos dividem.
struct ScreenCommon {
    explicit ScreenCommon(std::optional<VideoCodec> encoder) : codec(std::move(encoder)) {}

    const std::optional<VideoCodec> codec;
    DisplayBoard board;
    Desk desk{board.environment()};
    // Executa em ordem tudo o que pode demorar, e quem chama nunca espera pelo macOS. Último membro: suas
    // tarefas usam os outros.
    ThreadExecutor desktop{"desktop"};
};

class MacScreen final : public VirtualScreen {
  public:
    // Quando a última tela sem toque deste aparelho foi dispensada.
    using Touchless = std::shared_ptr<std::atomic<Micros::rep>>;

    // `number` é o do aparelho.
    MacScreen(ScreenCommon& common, std::int32_t number, bool withTouch, Touchless touchless,
              Events events);
    ~MacScreen() override;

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
    const Touchless touchless_;
    std::shared_ptr<Work> work_;
};

} // namespace md
