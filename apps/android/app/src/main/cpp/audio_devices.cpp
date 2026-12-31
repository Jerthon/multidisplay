#include "audio_devices.hpp"

#include <algorithm>
#include <utility>

#include "md/core/clock.hpp"
#include "md/core/log.hpp"

namespace md::android {
namespace {

// Trocar de alto-falante para fone derruba o dispositivo antes de o novo ficar pronto.
constexpr Millis kReopenDelay{120};
constexpr int kMaxAttempts = 5;
// Variação de volume por amostra: de mudo a pleno em 10 ms, sem estalo.
constexpr float kGainStep = 1.0F / 480.0F;

} // namespace

AudioDevices::AudioDevices(AudioReceiver& playback, AudioSender& microphone, Hooks hooks)
    : playback_(playback), microphone_(microphone), hooks_(std::move(hooks)),
      thread_([this] { run(); }) {}

AudioDevices::~AudioDevices() {
    shutdown();
}

void AudioDevices::shutdown() {
    {
        const std::lock_guard lock(mutex_);
        if (std::exchange(stopping_, true)) return;
    }
    changed_.notify_all();
    thread_.join();
}

void AudioDevices::apply(bool playback, bool microphone) {
    {
        const std::lock_guard lock(mutex_);
        wantSpeaker_ = playback;
        wantMicrophone_ = microphone;
    }
    changed_.notify_all();
}

void AudioDevices::run() {
    DeviceRef speaker;
    DeviceRef microphone;
    int speakerAttempts = 0;
    int microphoneAttempts = 0;
    std::unique_lock lock(mutex_);
    while (true) {
        changed_.wait(lock, [&] {
            return stopping_ || speakerBroken_ || microphoneBroken_ ||
                   wantSpeaker_ != (speaker != nullptr) ||
                   wantMicrophone_ != (microphone != nullptr);
        });
        const bool openSpeakerNow = wantSpeaker_ && !stopping_;
        const bool openMicrophoneNow = wantMicrophone_ && !stopping_;
        const bool speakerLost = std::exchange(speakerBroken_, false);
        const bool microphoneLost = std::exchange(microphoneBroken_, false);
        const bool stopping = stopping_;
        // Fechar espera o fim da função de tempo real, que não pode encontrar a trava presa.
        lock.unlock();
        if (speaker && (!openSpeakerNow || speakerLost)) {
            speaker.reset();
            const AudioReceiver::Stats stats = playback_.stats();
            log::debug("som",
                       "saída fechada: {} blocos disfarçados, {} atrasados, espera de {:.0f} ms",
                       stats.concealed, stats.late, stats.targetMs);
        }
        if (!openMicrophoneNow || microphoneLost) microphone.reset();
        if (stopping) return;

        if (openSpeakerNow && !speaker) {
            gain_ = 0.0F;
            speaker = openSpeaker();
            ++speakerAttempts;
        }
        if (openMicrophoneNow && !microphone) {
            microphone = openMicrophone();
            ++microphoneAttempts;
        }
        // Quem desliga no meio das tentativas tem todas elas de novo na próxima vez.
        if (speaker || !openSpeakerNow) speakerAttempts = 0;
        if (microphone || !openMicrophoneNow) microphoneAttempts = 0;
        const bool speakerFailed = speakerAttempts >= kMaxAttempts;
        const bool microphoneFailed = microphoneAttempts >= kMaxAttempts;
        if (speakerFailed) hooks_.speakerFailed();
        if (microphoneFailed) hooks_.microphoneFailed();
        lock.lock();
        if (speakerFailed) {
            speakerAttempts = 0;
            wantSpeaker_ = false;
        }
        if (microphoneFailed) {
            microphoneAttempts = 0;
            wantMicrophone_ = false;
        }
        if (speakerAttempts > 0 || microphoneAttempts > 0) {
            changed_.wait_for(lock, kReopenDelay, [this] { return stopping_; });
        }
    }
}

void AudioDevices::render(std::span<float> out) {
    playback_.pull(out, SteadyClock::instance().now());
    const float target =
        paused_.load(std::memory_order_relaxed) ? 0.0F : volume_.load(std::memory_order_relaxed);
    for (std::size_t i = 0; i < out.size(); i += 2) {
        gain_ += std::clamp(target - gain_, -kGainStep, kGainStep);
        out[i] *= gain_;
        out[i + 1] *= gain_;
    }
}

void AudioDevices::speakerLost() {
    {
        const std::lock_guard lock(mutex_);
        speakerBroken_ = true;
    }
    changed_.notify_all();
}

void AudioDevices::microphoneLost() {
    {
        const std::lock_guard lock(mutex_);
        microphoneBroken_ = true;
    }
    changed_.notify_all();
}

} // namespace md::android
