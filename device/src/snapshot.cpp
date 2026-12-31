// Retrato da sessão em JSON para a interface do aparelho.
#include <nlohmann/json.hpp>

#include "md/device/engine.hpp"

namespace md {

std::string_view toString(DevicePhase phase) {
    switch (phase) {
    case DevicePhase::Idle: return "idle";
    case DevicePhase::Connecting: return "connecting";
    case DevicePhase::ComparingCode: return "comparing_code";
    case DevicePhase::AwaitingHost: return "awaiting_host";
    case DevicePhase::Connected: return "connected";
    case DevicePhase::Suspended: return "suspended";
    case DevicePhase::Reconnecting: return "reconnecting";
    }
    return "idle";
}

// Contrato com o Kotlin: DeviceState.kt lê estes mesmos nomes.
std::string toJson(const DeviceSnapshot& snapshot) {
    using Json = nlohmann::json;
    const auto size = [](Size value) { return Json{{"w", value.width}, {"h", value.height}}; };
    Json features = Json::object();
    for (const Feature feature : kAllFeatures) {
        const FeatureStatus& status = snapshot.features[index(feature)];
        features[std::string(toString(feature))] = {{"state", toString(status.state)},
                                                    {"reason", toString(status.reason)},
                                                    {"wanted", status.wanted}};
    }
    Json approvals = Json::array();
    for (const Feature feature : snapshot.approvals) approvals.push_back(toString(feature));
    return Json{
        {"phase", toString(snapshot.phase)},
        {"route", toString(snapshot.route)},
        {"host", snapshot.hostName},
        {"host_id", snapshot.hostId},
        {"address", snapshot.hostAddress},
        {"code", snapshot.pairingCode},
        {"reason", toString(snapshot.reason)},
        {"features", std::move(features)},
        {"approvals", std::move(approvals)},
        {"names",
         {{"speakers", snapshot.host.speakersName},
          {"microphone", snapshot.host.microphoneName},
          {"camera", snapshot.host.cameraName}}},
        {"screen",
         {{"display", size(snapshot.screen.display)},
          {"video", size(snapshot.screen.video)},
          {"fps", snapshot.screen.fps}}},
        {"quality",
         {{"video", size(snapshot.quality.video)},
          {"fps", snapshot.quality.fps},
          {"bitrate", snapshot.quality.bitrate},
          {"cause", toString(snapshot.quality.cause)}}},
        {"profile", toString(snapshot.profile)},
        {"camera", {{"front", snapshot.camera.front}, {"height", snapshot.camera.maxHeight}}},
        {"latency_ms", snapshot.latencyMs},
        {"rtt_ms", snapshot.rttMs}}
        .dump();
}

} // namespace md
