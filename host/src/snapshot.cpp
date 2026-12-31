// Retrato das sessões em JSON para a interface e a linha de comando.
#include <algorithm>
#include <utility>

#include <nlohmann/json.hpp>

#include "md/host/engine.hpp"
#include "placement_json.hpp"

namespace md {
namespace {

using Json = nlohmann::json;

Json sizeOf(Size size) {
    return {{"width", size.width}, {"height", size.height}};
}

Json describe(const SessionSnapshot& s) {
    Json features = Json::object();
    for (const Feature feature : kAllFeatures) {
        const FeatureStatus& status = s.features[index(feature)];
        features[toString(feature)] = {{"state", toString(status.state)},
                                       {"reason", toString(status.reason)},
                                       {"wanted", status.wanted}};
    }
    Json approvals = Json::array();
    for (const Feature feature : s.approvals) approvals.push_back(toString(feature));

    Json preferences{{"profile", toString(s.preferences.profile)},
                     {"orientation", toString(s.preferences.orientation)}};
    if (s.preferences.placement) put(preferences, *s.preferences.placement);
    return {{"number", s.number},
            {"phase", toString(s.phase)},
            {"route", toString(s.route)},
            {"reason", toString(s.reason)},
            {"device",
             {{"name", s.deviceName},
              {"id", s.deviceId},
              {"panel", sizeOf(s.device.panel)},
              {"frontCamera", s.device.frontCamera},
              {"backCamera", s.device.backCamera},
              {"microphone", s.device.microphone},
              {"touches", s.device.maxTouches}}},
            {"names",
             {{"speakers", s.abilities.speakers.label},
              {"microphone", s.abilities.microphone.label},
              {"camera", s.abilities.camera.label},
              {"cameraNode", s.abilities.camera.node},
              {"screen", s.abilities.screen}}},
            {"features", std::move(features)},
            {"approvals", std::move(approvals)},
            {"screenPhase", toString(s.screenPhase)},
            {"touchGranted", s.touchGranted},
            {"screen", sizeOf(s.screen.display)},
            {"screenOutput", s.screenOutput},
            {"misplaced", s.misplaced},
            {"mirrored", s.mirrored},
            {"quality",
             {{"level", s.quality.level},
              {"video", sizeOf(s.quality.video)},
              {"fps", s.quality.fps},
              {"bitrate", s.quality.bitrate},
              {"cause", toString(s.quality.cause)}}},
            {"camera",
             {{"front", s.camera.front},
              {"video", sizeOf(s.camera.video)},
              {"fps", s.camera.fps},
              {"maxHeight", s.cameraMaxHeight}}},
            {"preferences", std::move(preferences)},
            {"metrics",
             {{"screenFps", s.metrics.screenFps},
              {"screenMbps", s.metrics.screenMbps},
              {"latencyMs", s.metrics.latencyMs},
              {"rttMs", s.metrics.rttMs},
              {"lossRatio", s.metrics.lossRatio},
              {"cameraFps", s.metrics.cameraFps},
              {"encodeMs", s.metrics.encodeMs}}}};
}

} // namespace

std::string_view toString(HostPhase phase) {
    switch (phase) {
    case HostPhase::Idle: return "idle";
    case HostPhase::Connecting: return "connecting";
    case HostPhase::Connected: return "connected";
    case HostPhase::Suspended: return "suspended";
    case HostPhase::Waiting: return "waiting";
    }
    return "idle";
}

std::string_view toString(ScreenPhase phase) {
    switch (phase) {
    case ScreenPhase::Closed: return "closed";
    case ScreenPhase::Asking: return "asking";
    case ScreenPhase::Open: return "open";
    }
    return "closed";
}

// Contrato com as interfaces: a janela, a linha de comando e os ensaios leem estes nomes.
std::string toJson(const HostSnapshot& s, Micros now) {
    Json sessions = Json::array();
    for (const SessionSnapshot& session : s.sessions) {
        if (session.phase != HostPhase::Idle) sessions.push_back(describe(session));
    }
    const auto left = std::max(s.pairing.expires - now, Micros{0});
    const auto network = s.failures.find("");
    return Json{{"sessions", std::move(sessions)},
                {"pairing",
                 {{"open", s.pairing.open},
                  {"uri", s.pairing.uri},
                  {"secondsLeft", s.pairing.open ? left.count() / 1'000'000 : 0},
                  {"asking", s.pairing.asking},
                  {"name", s.pairing.name},
                  {"code", s.pairing.code}}},
                {"reason", toString(network != s.failures.end() ? network->second : Reason::None)}}
        .dump();
}

} // namespace md
