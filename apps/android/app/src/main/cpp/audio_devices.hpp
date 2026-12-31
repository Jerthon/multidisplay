// Alto-falante e microfone do aparelho. Os dispositivos só ficam abertos enquanto a função
// correspondente está ligada.
#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <span>
#include <thread>

#include "md/media/audio_receiver.hpp"
#include "md/media/audio_sender.hpp"

namespace md::android {

class AudioDevices {
  public:
    // Avisos ao motor e ao Kotlin.
    struct Hooks {
        // Identificador da captura, para o sistema ligar a ela o cancelador de eco.
        std::function<void(std::int32_t session)> microphoneOpened;
        std::function<void()> microphoneFailed;
        std::function<void()> speakerFailed;
    };

    AudioDevices(AudioReceiver& playback, AudioSender& microphone, Hooks hooks);
    ~AudioDevices();
    AudioDevices(const AudioDevices&) = delete;
    AudioDevices& operator=(const AudioDevices&) = delete;

    // Abrir um dispositivo pode demorar; quem chama não espera.
    void apply(bool playback, bool microphone);
    // Volume local, de 0 a 1. Não afeta o microfone nem o volume do sistema.
    void setVolume(float volume) { volume_ = volume; }
    // Silêncio temporário enquanto outro aplicativo usa o som.
    void setPaused(bool paused) { paused_ = paused; }
    // Fecha tudo e não abre mais nada.
    void shutdown();

    // ---- Usados pelos dispositivos abertos ----

    // Tempo real: sem travas, sem memória nova, sem JVM. Som estéreo intercalado.
    void render(std::span<float> out);
    void capture(std::span<const float> voice) { microphone_.push(voice); }
    // O dispositivo parou sozinho e não pode ser fechado de dentro do próprio aviso: run() cuida.
    void speakerLost();
    void microphoneLost();

  private:
    // Dispositivo aberto. A destruição espera o fim da função de tempo real.
    struct Device {
        Device() = default;
        Device(const Device&) = delete;
        Device& operator=(const Device&) = delete;
        virtual ~Device() = default;
    };
    using DeviceRef = std::unique_ptr<Device>;
    struct AAudioDevice;
    struct OpenSlPlayer;
    struct OpenSlRecorder;

    void run();
    // Em audio_aaudio.cpp ou, para aparelhos antigos, em audio_opensl.cpp. Nulo quando não abre.
    [[nodiscard]] DeviceRef openSpeaker();
    [[nodiscard]] DeviceRef openMicrophone();

    AudioReceiver& playback_;
    AudioSender& microphone_;
    const Hooks hooks_;

    std::atomic<float> volume_{1.0F};
    std::atomic<bool> paused_{false};
    float gain_ = 0.0F; // só a thread de reprodução

    std::mutex mutex_;
    std::condition_variable changed_;
    bool wantSpeaker_ = false;
    bool wantMicrophone_ = false;
    bool speakerBroken_ = false;
    bool microphoneBroken_ = false;
    bool stopping_ = false;
    std::thread thread_;
};

} // namespace md::android
