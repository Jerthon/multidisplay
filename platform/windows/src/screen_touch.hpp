// Toque na tela de um aparelho, entregue ao Windows como o de um painel de verdade.
#pragma once

#include <array>
#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

#include <windows.h>

#include "md/core/touch.hpp"

namespace md::win {

class ScreenTouch final : public TouchInjector {
  public:
    // Nulo quando o Windows não oferece a função.
    [[nodiscard]] static std::unique_ptr<ScreenTouch> open();
    ~ScreenTouch() override;

    // A tela em que os dedos caem, pelo nome que o Windows lhe dá.
    void follow(std::wstring device);
    // Os dedos saem, e os próximos esperam, enquanto durar qualquer uma: a imagem parada, que pode voltar
    // com outro tamanho, e as telas mudando de lugar.
    enum class Change : std::uint8_t { Picture, Placement };
    void hold(Change change, bool ongoing);

    void down(std::uint8_t id, PointF position) override;
    void move(std::uint8_t id, PointF position) override;
    void up(std::uint8_t id) override { lift(id, false); }
    void cancel(std::uint8_t id) override { lift(id, true); }
    void frame() override;
    [[nodiscard]] bool ready(TouchPhase next) const override;

  private:
    struct Contact {
        POINTER_FLAGS flags = POINTER_FLAG_NONE; // nenhum: o dedo não está na tela
        POINT at{};
    };

    explicit ScreenTouch(HSYNTHETICPOINTERDEVICE device);
    void place(Contact& contact, PointF position) const;
    void lift(std::uint8_t id, bool cancelled);
    [[nodiscard]] bool held() const { return picture_ || placement_; }
    [[nodiscard]] bool pressed() const;
    void inject();
    void cancelAll();
    void keepAlive();

    const HSYNTHETICPOINTERDEVICE device_;
    mutable std::mutex mutex_;
    std::condition_variable changed_;
    std::wstring screen_;
    RectF area_;
    std::array<Contact, kMaxContacts> contacts_{};
    bool picture_ = true; // até vir a primeira imagem
    bool placement_ = false;
    bool stopping_ = false;
    std::thread thread_; // por último: usa os anteriores
};

} // namespace md::win
