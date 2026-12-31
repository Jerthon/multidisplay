// Tela de um aparelho no Windows: monitor virtual, captura, toque e lugar atrás de um único objeto.
#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <utility>

#include "displays.hpp"
#include "h264_encoder.hpp"
#include "md/core/executor.hpp"
#include "md/host/desk.hpp"
#include "md/host/platform.hpp"

namespace md::win {

// O que as telas de todos os aparelhos dividem.
struct ScreenCommon {
    explicit ScreenCommon(std::optional<VideoCodec> encoder) : codec(std::move(encoder)) {}

    const std::optional<VideoCodec> codec;
    Desk desk{desktopLayout()};
    // Executa em ordem tudo o que pode demorar, e quem chama nunca espera pelo Windows. Último membro:
    // suas tarefas usam os outros.
    ThreadExecutor desktop{"desktop"};
};

class WindowsScreen final : public VirtualScreen {
  public:
    // `number` é o do aparelho.
    WindowsScreen(ScreenCommon& common, std::int32_t number, bool withTouch, Events events);
    ~WindowsScreen() override;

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

} // namespace md::win
