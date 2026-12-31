// O som no macOS: o que toca neste computador e a voz do aparelho em um cabo de áudio virtual.
#pragma once

#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <thread>

#include "md/host/platform.hpp"

namespace md {

// Ouve o que os programas tocam neste computador. O que o próprio MultiDisplay toca fica de fora.
class DesktopSound final : public AudioDevice {
  public:
    // Thread do sistema: amostras estéreo intercaladas a 48 kHz.
    using Sink = std::function<void(std::span<const float>)>;
    explicit DesktopSound(Sink sink);
    ~DesktopSound() override; // depois disto, nada mais é entregue
    void setActive(bool active) override;

  private:
    struct Impl;
    const std::shared_ptr<Impl> impl_; // dividido com as respostas do sistema ainda a caminho
};

// Um cabo de áudio virtual instalado pela pessoa: o que um programa toca nele, outro grava.
struct AudioCable {
    std::string name; // o que a pessoa lê na lista de microfones
    std::string uid;
};
// O BlackHole deste computador. Vazio quando não está instalado.
[[nodiscard]] std::optional<AudioCable> findCable();

// Toca a voz do aparelho no cabo, e só enquanto algum programa gravar dele: uma saída aberta impede o
// Mac de adormecer sozinho.
class CableMicrophone final : public AudioDevice {
  public:
    // Thread de tempo real do sistema: precisa preencher tudo, em mono a 48 kHz.
    using Source = std::function<void(std::span<float>)>;
    CableMicrophone(std::string uid, Source source);
    ~CableMicrophone() override;
    void setActive(bool active) override;

  private:
    void run();

    const std::string uid_;
    const Source source_;
    std::mutex mutex_;
    std::condition_variable changed_;
    bool active_ = false;
    bool stopping_ = false;
    std::thread thread_; // por último: usa os anteriores
};

} // namespace md
