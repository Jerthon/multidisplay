// Toque vindo do aparelho. O computador nunca pode ficar com um contato preso, nem quando o
// ambiente faz os toques esperarem.
#include <array>
#include <cstdlib>

#include "md/core/touch.hpp"
#include "records.hpp"

namespace {

// Confere que cada contato só anda ou termina depois de ter começado.
class Desktop final : public md::TouchInjector {
  public:
    // Um ambiente ocupado recusa três perguntas em cada quatro.
    explicit Desktop(bool busy) : busy_(busy) {}
    [[nodiscard]] bool ready(md::TouchPhase) const override {
        return !busy_ || ++questions_ % 4 == 0;
    }
    void down(std::uint8_t id, md::PointF position) override {
        if (pressed_.at(id)) std::abort();
        inside(position);
        pressed_.at(id) = true;
    }
    void move(std::uint8_t id, md::PointF position) override {
        if (!pressed_.at(id)) std::abort();
        inside(position);
    }
    void up(std::uint8_t id) override { release(id); }
    void cancel(std::uint8_t id) override { release(id); }
    void frame() override {}
    [[nodiscard]] bool idle() const {
        for (const bool pressed : pressed_) {
            if (pressed) return false;
        }
        return true;
    }

  private:
    void release(std::uint8_t id) {
        if (!pressed_.at(id)) std::abort();
        pressed_.at(id) = false;
    }
    static void inside(md::PointF position) {
        if (!(position.x >= 0 && position.x <= 1 && position.y >= 0 && position.y <= 1)) {
            std::abort();
        }
    }
    const bool busy_;
    mutable unsigned questions_ = 0;
    std::array<bool, 256> pressed_{};
};

// Percorre a mesma conversa com e sem espera.
void replay(md::BytesView data, bool busy) {
    Desktop desktop(busy);
    md::TouchReceiver receiver(desktop);
    receiver.setLayout(1);
    receiver.setEnabled(true);
    std::uint32_t layout = 1;
    md::fuzz::forEachRecord(data, [&](md::BytesView frame, md::Micros now) {
        // Um registro vazio representa a troca de layout no meio do gesto.
        if (frame.empty()) receiver.setLayout(++layout % 2 + 1);
        (void)receiver.receive(frame, now);
        // Quem espera sempre tem hora marcada no futuro; senão o computador ficaria girando em
        // falso.
        if (const auto next = receiver.deliver(now); next && *next <= now) std::abort();
    });
    receiver.cancelAll();
    if (!desktop.idle()) std::abort();
}

} // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    replay({data, size}, false);
    replay({data, size}, true);
    return 0;
}
