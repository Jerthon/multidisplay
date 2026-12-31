// Alto-falante e microfone, pela unidade de entrada e saída do iOS. Ela e a sessão de som do aplicativo só
// ficam abertas enquanto uma das funções está ligada.
#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <functional>
#include <memory>

#import <AVFAudio/AVFAudio.h>
#import <AudioToolbox/AudioToolbox.h>

#include "md/core/types.hpp"
#include "md/media/audio_receiver.hpp"
#include "md/media/audio_sender.hpp"

namespace md::ios {

class AudioDevices {
  public:
    // A função parou por conta do sistema, e só volta quando alguém a ligar.
    struct Hooks {
        std::function<void(Reason)> playbackLost;
        std::function<void(Reason)> microphoneLost;
    };

    AudioDevices(AudioReceiver& playback, AudioSender& microphone, Hooks hooks);
    ~AudioDevices();
    AudioDevices(const AudioDevices&) = delete;
    AudioDevices& operator=(const AudioDevices&) = delete;

    // Abrir pode demorar; quem chama não espera.
    void apply(bool playback, bool microphone);
    // Volume local, de 0 a 1. Não afeta o microfone nem o volume do sistema.
    void setVolume(float volume) { volume_ = volume; }
    // Fecha tudo e não abre mais nada.
    void close();

  private:
    struct Use {
        bool playback = false;
        bool microphone = false;
        [[nodiscard]] bool any() const { return playback || microphone; }
        friend bool operator==(const Use&, const Use&) = default;
    };

    // Maior ciclo que o iOS entrega, com a tela apagada ou um fone sem fio lento.
    static constexpr UInt32 kMaxSlice = 4096;

    void observe(NSNotificationName name, void (^handler)(NSDictionary* details));
    // ---- Na fila de som ----
    void refresh();
    // None quando abriu.
    [[nodiscard]] Reason open(Use use);
    [[nodiscard]] bool prepare(Use use);
    void closeUnit();
    void giveUp(Use use, Reason reason);
    void giveTurnBack();
    void interruptionChanged(bool began);
    void routeChanged();
    template <class T>
    [[nodiscard]] bool set(AudioUnitPropertyID property, AudioUnitScope scope,
                           AudioUnitElement element, const T& value);
    // ---- Tempo real: sem travas e sem memória nova ----
    static OSStatus onRender(void* self, AudioUnitRenderActionFlags* flags,
                             const AudioTimeStamp* time, UInt32 bus, UInt32 frames,
                             AudioBufferList* data);
    static OSStatus onCapture(void* self, AudioUnitRenderActionFlags* flags,
                              const AudioTimeStamp* time, UInt32 bus, UInt32 frames,
                              AudioBufferList* data);
    void render(float* out, std::size_t frames);

    AudioReceiver& playback_;
    AudioSender& microphone_;
    const Hooks hooks_;
    const dispatch_queue_t queue_;
    NSMutableArray<id<NSObject>>* const observers_ = [NSMutableArray array];

    // Só a fila de som usa.
    Use wanted_;
    Use open_;
    int attempts_ = 0;
    bool interrupted_ = false;
    double rate_ = 0.0; // da saída do aparelho quando a unidade abriu

    // Trocados só com a unidade parada.
    AudioUnit unit_ = nullptr;
    bool mono_ = false;

    // Só a thread de tempo real.
    std::array<float, std::size_t{kMaxSlice} * 2> mix_{};
    std::array<float, kMaxSlice> voice_{};
    float gain_ = 0.0F;

    std::atomic<float> volume_{1.0F};
    // Quem chega atrasado à fila confere se este objeto ainda existe.
    std::shared_ptr<void> alive_ = std::make_shared<char>();
};

} // namespace md::ios
