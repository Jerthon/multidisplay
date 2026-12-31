// Som com o Windows: o que toca neste computador, ouvido por nós, e o que nós tocamos.
#pragma once

#include <atomic>
#include <functional>
#include <span>
#include <string>
#include <thread>

#include "md/host/platform.hpp"
#include "md/windows/win32.hpp"

namespace md::win {

// Ouve a saída padrão, inclusive depois que a pessoa a troca. Sem nada tocando, nada é entregue.
class DesktopSound final : public AudioDevice {
  public:
    // Thread própria: amostras estéreo intercaladas a 48 kHz.
    using Sink = std::function<void(std::span<const float>)>;
    explicit DesktopSound(Sink sink);
    ~DesktopSound() override;
    void setActive(bool active) override;

  private:
    void run();
    // Volta quando é preciso abrir de novo ou quando ninguém mais ouve.
    void listen();

    const Sink sink_;
    std::atomic<bool> active_{false};
    const Handle changed_ = newEvent(); // ligado, desligado ou no fim
    std::atomic<bool> stopping_{false};
    std::thread thread_; // por último: usa os anteriores
};

// Toca em uma saída enquanto o objeto existir.
class Playback {
  public:
    // Thread própria: precisa preencher tudo, a 48 kHz.
    using Source = std::function<void(std::span<float>)>;
    // `wanted` diz se vale a pena tocar agora; vazio, toca sempre. Uma saída aberta impede o computador de
    // adormecer sozinho.
    Playback(std::wstring endpoint, WORD channels, Source source, std::function<bool()> wanted);
    ~Playback();
    Playback(const Playback&) = delete;
    Playback& operator=(const Playback&) = delete;

  private:
    void run();
    void play();

    const std::wstring endpoint_; // vazio na saída padrão
    const WORD channels_;
    const Source source_;
    const std::function<bool()> wanted_;
    const Handle stop_ = newEvent();
    std::thread thread_; // por último: usa os anteriores
};

} // namespace md::win
