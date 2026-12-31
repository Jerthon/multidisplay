// Aparelho simulado: o motor verdadeiro com sistema operacional de mentira.
#pragma once

#include <optional>
#include <vector>

#include "md/device/engine.hpp"
#include "md/media/h264.hpp"
#include "observed.hpp"

namespace md::test {

struct FakePlatform final : DevicePlatform, Observed {
    void snapshotChanged(const DeviceSnapshot& s) override {
        change([&] {
            snapshot = s;
            phases.push_back(s.phase);
        });
    }
    void screenConfigured(const msg::ScreenConfig& c) override {
        change([&] {
            ++configured;
            screen = c;
        });
    }
    void screenFrame(Message&& m) override {
        change([&] { frames.push_back(std::move(m)); });
    }
    void screenStopped() override {
        change([&] { ++stopped; });
    }
    void cameraPlanned(const std::optional<CameraPlan>& p) override {
        change([&] { plan = p; });
    }
    void cameraKeyframeNeeded() override {
        change([&] { ++cameraKeyframes; });
    }
    void audioPlanned(bool p, bool m) override {
        change([&] {
            playing = p;
            recording = m;
        });
    }
    // Para uso dentro de wait(); fora dele, now() devolve uma cópia tirada sob a trava.
    [[nodiscard]] FeatureState state(Feature f) const { return snapshot.features[index(f)].state; }
    [[nodiscard]] DeviceSnapshot now() {
        return read([this] { return snapshot; });
    }
    // Para uso dentro de wait() ou read().
    [[nodiscard]] bool awaitingUnlock() const {
        return snapshot.phase == DevicePhase::Reconnecting && snapshot.reason == Reason::Locked;
    }
    // Microfone ou câmera em uso agora.
    [[nodiscard]] bool sensing() {
        return read([this] { return recording || plan.has_value(); });
    }

    DeviceSnapshot snapshot;
    std::vector<DevicePhase> phases;
    msg::ScreenConfig screen;
    std::vector<Message> frames;
    std::optional<CameraPlan> plan;
    int cameraKeyframes = 0;
    int configured = 0;
    int stopped = 0;
    bool playing = false;
    bool recording = false;
};

// Menor quadro de referência completo: parâmetros e imagem.
inline Bytes keyframeBytes() {
    Bytes data;
    h264::appendNal(data, Bytes{0x67, 9, 9, 9});
    h264::appendNal(data, Bytes{0x68, 9, 9, 9});
    h264::appendNal(data, Bytes{0x65, 9, 9, 9});
    return data;
}

} // namespace md::test
