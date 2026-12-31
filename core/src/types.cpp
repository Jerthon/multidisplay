#include "md/core/types.hpp"

#include <utility>

namespace md {
namespace {

// Tabela única por enumeração: a conversão de ida e a de volta nunca divergem.
template <class E, std::size_t N>
using NameTable = std::array<std::pair<E, std::string_view>, N>;

constexpr NameTable<Feature, 5> kFeatures{{
    {Feature::Screen, "screen"},
    {Feature::Touch, "touch"},
    {Feature::Playback, "playback"},
    {Feature::Microphone, "microphone"},
    {Feature::Camera, "camera"},
}};

constexpr NameTable<FeatureState, 4> kFeatureStates{{
    {FeatureState::Unavailable, "unavailable"},
    {FeatureState::Off, "off"},
    {FeatureState::Requested, "requested"},
    {FeatureState::On, "on"},
}};

constexpr NameTable<QualityProfile, 3> kProfiles{{
    {QualityProfile::Automatic, "automatic"},
    {QualityProfile::Reading, "reading"},
    {QualityProfile::Fluidity, "fluidity"},
}};

constexpr NameTable<RouteKind, 2> kRoutes{{
    {RouteKind::Usb, "usb"},
    {RouteKind::Lan, "lan"},
}};

constexpr NameTable<StreamId, 6> kStreams{{
    {StreamId::Control, "control"},
    {StreamId::Touch, "touch"},
    {StreamId::Playback, "playback"},
    {StreamId::Microphone, "microphone"},
    {StreamId::Screen, "screen"},
    {StreamId::Camera, "camera"},
}};

constexpr NameTable<Reason, 19> kReasons{{
    {Reason::None, "none"},
    {Reason::UserRequest, "user_request"},
    {Reason::PermissionDenied, "permission_denied"},
    {Reason::SensorBusy, "sensor_busy"},
    {Reason::Unsupported, "unsupported"},
    {Reason::LinkLost, "link_lost"},
    {Reason::Unreachable, "unreachable"},
    {Reason::Background, "background"},
    {Reason::Locked, "locked"},
    {Reason::Revoked, "revoked"},
    {Reason::Timeout, "timeout"},
    {Reason::ProtocolError, "protocol_error"},
    {Reason::NotPaired, "not_paired"},
    {Reason::Busy, "busy"},
    {Reason::Congestion, "congestion"},
    {Reason::Thermal, "thermal"},
    {Reason::Performance, "performance"},
    {Reason::Replaced, "replaced"},
    {Reason::Internal, "internal"},
}};

template <class Table, class E>
std::string_view nameOf(const Table& table, E value) {
    for (const auto& [key, name] : table) {
        if (key == value) return name;
    }
    return "unknown";
}

template <class E, std::size_t N>
std::optional<E> valueOf(const NameTable<E, N>& table, std::string_view text) {
    for (const auto& [key, name] : table) {
        if (name == text) return key;
    }
    return std::nullopt;
}

} // namespace

std::string_view toString(Feature value) {
    return nameOf(kFeatures, value);
}
std::string_view toString(FeatureState value) {
    return nameOf(kFeatureStates, value);
}
std::string_view toString(QualityProfile value) {
    return nameOf(kProfiles, value);
}
std::string_view toString(RouteKind value) {
    return nameOf(kRoutes, value);
}
std::string_view toString(Reason value) {
    return nameOf(kReasons, value);
}
std::string_view toString(StreamId value) {
    return nameOf(kStreams, value);
}

std::optional<Feature> featureFromString(std::string_view text) {
    return valueOf(kFeatures, text);
}
std::optional<FeatureState> featureStateFromString(std::string_view text) {
    return valueOf(kFeatureStates, text);
}
std::optional<QualityProfile> qualityProfileFromString(std::string_view text) {
    return valueOf(kProfiles, text);
}
std::optional<Reason> reasonFromString(std::string_view text) {
    return valueOf(kReasons, text);
}

} // namespace md
