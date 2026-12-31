// Toque no macOS, que não conhece telas de toque: um dedo faz o que faria o mouse, e dois rolam a página.
#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <mutex>
#include <optional>

#include <CoreGraphics/CoreGraphics.h>

#include "md/core/clock.hpp"
#include "md/core/touch.hpp"
#include "md/core/types.hpp"
#include "md/macos/cf.hpp"

namespace md {

class MouseTouch final : public TouchInjector {
  public:
    // O lugar da tela agora, nas coordenadas do macOS, em que a principal começa em (0, 0).
    using Area = std::function<RectF()>;
    using Post = std::function<void(CGEventRef)>;

    explicit MouseTouch(Area area, Post post = deliver,
                        const Clock& clock = SteadyClock::instance());
    ~MouseTouch() override;

    // O botão é solto, e os próximos dedos esperam, enquanto durar qualquer uma: a imagem parada, que
    // pode voltar com outro tamanho, e as telas mudando de lugar.
    enum class Change : std::uint8_t { Picture, Placement };
    void hold(Change change, bool ongoing);

    void down(std::uint8_t id, PointF position) override;
    void move(std::uint8_t id, PointF position) override;
    void up(std::uint8_t id) override { lift(id, false); }
    void cancel(std::uint8_t id) override { lift(id, true); }
    void frame() override;
    [[nodiscard]] bool ready(TouchPhase next) const override;

  private:
    enum class Gesture : std::uint8_t {
        None,
        Tap,  // um dedo encostou e ainda não andou
        Drag, // o botão está apertado
        Scroll,
        Spent, // o que resta de uma rolagem, que não pode virar um arraste
    };

    static void deliver(CGEventRef event);
    void lift(std::uint8_t id, bool cancelled);
    void press();
    void release(PointF point);
    void click();
    void scroll();
    void letGo();
    void mouse(CGEventType type, PointF point);
    [[nodiscard]] bool held() const { return picture_ || placement_; }
    [[nodiscard]] int fingers() const;
    [[nodiscard]] PointF center() const;

    const Area where_;
    const Post post_;
    const Clock& clock_;
    const cf::Owned<CGEventSourceRef> source_;

    mutable std::mutex mutex_;
    RectF area_;
    std::array<std::optional<PointF>, kMaxContacts> contacts_{}; // na área de trabalho
    Gesture gesture_ = Gesture::None;
    PointF origin_;     // onde o primeiro dedo encostou
    Micros begunAt_{0}; // e quando
    PointF center_;     // dos dedos, até onde a rolagem já foi avisada
    PointF carry_;      // fração de ponto que ainda não coube em um aviso
    std::int64_t clicks_ = 1;
    PointF tapped_;                  // o último clique
    std::optional<Micros> tappedAt_; // vazio quando o próximo não pode ser duplo
    bool picture_ = true;            // até vir a primeira imagem
    bool placement_ = false;
};

} // namespace md
