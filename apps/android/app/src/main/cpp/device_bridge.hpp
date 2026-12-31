// Liga o motor do aparelho ao Android: vídeo e som ficam nesta camada; câmera, permissões e
// interface são avisadas no Kotlin.
#pragma once

#include <memory>
#include <optional>
#include <string>

#include <jni.h>

#include "audio_devices.hpp"
#include "jni_support.hpp"
#include "md/device/engine.hpp"
#include "screen_player.hpp"

namespace md::android {

class DeviceBridge final : private DevicePlatform {
  public:
    // `listener` implementa EngineListener.
    DeviceBridge(JNIEnv* env, jobject listener, Identity identity, std::string name,
                 std::string trusted);
    ~DeviceBridge() override;

    [[nodiscard]] DeviceEngine& engine() { return *engine_; }
    [[nodiscard]] ScreenPlayer& screen() { return *screen_; }
    [[nodiscard]] AudioDevices& audio() { return *audio_; }

    // Quadro H.264 da câmera, como sai do codificador do Android.
    void sendCamera(std::uint32_t epoch, BytesView data, Micros captured, bool keyframe,
                    bool parameters);

  private:
    void snapshotChanged(const DeviceSnapshot& snapshot) override;
    void screenConfigured(const msg::ScreenConfig& config) override;
    void screenFrame(Message&& frame) override;
    void screenStopped() override;
    void cameraPlanned(const std::optional<CameraPlan>& plan) override;
    void cameraKeyframeNeeded() override;
    void audioPlanned(bool playback, bool microphone) override;

    template <class... Args>
    void notify(jmethodID method, const char* where, Args... args);

    GlobalRef listener_;
    // Métodos do Kotlin, procurados uma vez só: a busca por nome é cara.
    struct Methods {
        jmethodID state = nullptr;
        jmethodID picture = nullptr;
        jmethodID cameraPlan = nullptr;
        jmethodID cameraClosed = nullptr;
        jmethodID cameraKeyframe = nullptr;
        jmethodID audio = nullptr;
        jmethodID microphoneOpened = nullptr;
        jmethodID saveTrusted = nullptr;
    } methods_;

    // SPS e PPS que o codificador entrega uma única vez, antes do primeiro quadro.
    Bytes cameraParameters_;

    std::unique_ptr<ScreenPlayer> screen_;
    std::unique_ptr<AudioDevices> audio_;
    std::unique_ptr<DeviceEngine> engine_;
};

} // namespace md::android
