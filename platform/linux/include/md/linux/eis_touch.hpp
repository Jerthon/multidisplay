// Toque pela libei. No KDE quem toca é KwinTouch (decisão 0015).
#pragma once

#include <array>
#include <atomic>
#include <mutex>
#include <optional>
#include <string>
#include <thread>

#include "md/linux/screen_touch.hpp"

struct ei;
struct ei_device;
struct ei_touch;
struct sd_bus;

namespace md {

class EisTouch final : public ScreenTouch {
  public:
    EisTouch(UniqueFd channel, std::string mappingId, Changed changed);
    ~EisTouch() override;

    void down(std::uint8_t id, PointF position) override;
    void move(std::uint8_t id, PointF position) override;
    void up(std::uint8_t id) override;
    void cancel(std::uint8_t id) override;
    void frame() override;
    [[nodiscard]] bool ready(TouchPhase next) const override;

    // Só volta quando a saída dos dedos foi entregue: antes disso, a troca do dispositivo os prenderia.
    void hold(Change change, bool ongoing) override;
    // Falso se houver um dedo encostado ou que acabou de sair.
    [[nodiscard]] bool suspend() override;
    void resume(bool answered) override;
    [[nodiscard]] std::optional<RectF> region() const override;

  private:
    // A última mudança mandada ao ambiente: quando saiu e, depois de confirmada, quando foi entregue.
    struct Receipt {
        bool pending = false;
        Micros at{0};
    };

    void run();
    void dispatch();
    void adopt(ei_device* device);
    void release();
    [[nodiscard]] int confirm(sd_bus* bus);
    [[nodiscard]] static bool settled(const Receipt& receipt);
    [[nodiscard]] bool delivered() const;
    [[nodiscard]] std::optional<PointF> locate(PointF normalized) const;

    const std::string mappingId_;
    const bool merges_; // o ambiente junta, para as janelas, o que chega perto demais
    const Changed changed_;
    UniqueFd wake_;
    std::atomic<bool> stopping_{false};
    // A libei não é segura entre threads; tudo passa por esta trava.
    mutable std::mutex mutex_;
    ei* context_ = nullptr;
    ei_device* device_ = nullptr;
    std::optional<RectF> region_;
    bool emulating_ = false;
    std::uint32_t sequence_ = 0;
    std::array<ei_touch*, kMaxContacts> touches_{};
    std::array<bool, 2> ongoing_{}; // por Change
    bool suspended_ = false;
    std::uint32_t outgoing_ = 0; // `sequence_` do dispositivo que vai sair
    bool landed_ = false;        // mudanças ainda sem frame()
    bool lifted_ = false;
    Receipt landing_;         // o último dedo que encostou
    Receipt lifting_;         // o último que saiu
    Micros replacementBy_{0}; // até quando esperar o dispositivo novo
    std::thread thread_;
};

} // namespace md
