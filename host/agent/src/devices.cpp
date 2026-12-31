// Junta o que cada parte sabe de um aparelho. O cabo o conhece por uma marca, a rede e o motor, pela
// impressão digital, e quem liga as duas coisas é a primeira sessão pelo cabo.
#include "devices.hpp"

#include <algorithm>
#include <tuple>

namespace md {
namespace {

DeviceStatus statusOf(HostPhase phase) {
    switch (phase) {
    case HostPhase::Idle: return DeviceStatus::Absent;
    case HostPhase::Connecting: return DeviceStatus::Opening;
    case HostPhase::Connected: return DeviceStatus::Connected;
    case HostPhase::Suspended: return DeviceStatus::Suspended;
    case HostPhase::Waiting: return DeviceStatus::Waiting;
    }
    return DeviceStatus::Absent;
}

DeviceStatus statusOf(CableState state) {
    switch (state) {
    case CableState::Found: return DeviceStatus::Available;
    case CableState::Switching: return DeviceStatus::Switching;
    case CableState::WaitingApp: return DeviceStatus::WaitingApp;
    case CableState::Connected: return DeviceStatus::Opening; // apresentando-se
    case CableState::NoAccess: return DeviceStatus::NoAccess;
    case CableState::Unsupported: return DeviceStatus::Unsupported;
    }
    return DeviceStatus::Available;
}

} // namespace

std::string_view toString(DeviceStatus status) {
    switch (status) {
    case DeviceStatus::Absent: return "absent";
    case DeviceStatus::Available: return "available";
    case DeviceStatus::Switching: return "switching";
    case DeviceStatus::WaitingApp: return "waiting_app";
    case DeviceStatus::Opening: return "opening";
    case DeviceStatus::Connected: return "connected";
    case DeviceStatus::Suspended: return "suspended";
    case DeviceStatus::Waiting: return "waiting";
    case DeviceStatus::NoAccess: return "no_access";
    case DeviceStatus::Unsupported: return "unsupported";
    }
    return "absent";
}

bool inSession(DeviceStatus status) {
    return status == DeviceStatus::Connected || status == DeviceStatus::Suspended ||
           status == DeviceStatus::Waiting;
}

std::string portOf(const CableDevice& device) {
    return "usb:" + device.id;
}

std::vector<DeviceRow> listDevices(const std::vector<TrustedPeer>& trusted,
                                   const HostSettings& settings, const HostSnapshot& snapshot,
                                   const std::vector<CableDevice>& cable) {
    std::vector<DeviceRow> rows;
    const auto rowOf = [&](const std::string& key) {
        const auto found = std::ranges::find(rows, key, &DeviceRow::key);
        return found != rows.end() ? &*found : nullptr;
    };
    for (const TrustedPeer& peer : trusted) {
        const Choice& touch = peer.choices[index(Feature::Touch)];
        DeviceRow& row = rows.emplace_back();
        row.key = toHex(peer.id);
        row.name = peer.name;
        row.paired = true;
        row.pairedAt = peer.pairedAt;
        row.touchAllowed = touch.allowed || touch.wanted.value_or(false);
        const auto known = settings.devices.find(row.key);
        if (known != settings.devices.end()) row.number = known->second.number;
        const auto session =
            std::ranges::find(snapshot.sessions, row.key, &SessionSnapshot::deviceId);
        if (session == snapshot.sessions.end()) continue;
        row.status = statusOf(session->phase);
        row.reason = session->reason;
    }
    // Quem nunca se conectou ainda não tem número.
    std::ranges::sort(rows, {}, [](const DeviceRow& row) {
        return std::tuple(row.number == 0, row.number, row.pairedAt, row.key);
    });

    // A sessão em andamento diz com certeza de quem é a porta; sem ela, vale a marca da última vez.
    const auto ownerOf = [&](const CableDevice& device) -> DeviceRow* {
        for (const SessionSnapshot& session : snapshot.sessions) {
            if (session.phase != HostPhase::Idle && session.origin == portOf(device)) {
                return rowOf(session.deviceId);
            }
        }
        for (const auto& [id, preferences] : settings.devices) {
            if (device.mark.empty() || preferences.cable != device.mark) continue;
            DeviceRow* row = rowOf(id);
            if (row != nullptr && row->port.empty()) return row;
        }
        return nullptr;
    };
    for (const CableDevice& device : cable) {
        DeviceRow* row = ownerOf(device);
        if (row == nullptr) {
            row = &rows.emplace_back();
            row->key = portOf(device);
            row->name = device.name;
        }
        row->port = portOf(device);
        if (row->status == DeviceStatus::Absent) row->status = statusOf(device.state);
        const auto failure = snapshot.failures.find(row->port);
        if (failure != snapshot.failures.end()) row->reason = failure->second;
    }
    for (const NearbyDevice& device : snapshot.nearby) {
        DeviceRow* row = rowOf(device.deviceId);
        if (row == nullptr) continue;
        row->nearby = true;
        if (row->status != DeviceStatus::Absent && row->status != DeviceStatus::Available) continue;
        row->status = device.invited ? DeviceStatus::Opening : DeviceStatus::Available;
    }
    // Com a conexão a caminho ou aberta, o que deu errado antes já não interessa.
    for (DeviceRow& row : rows) {
        const bool resting =
            row.status == DeviceStatus::Absent || row.status == DeviceStatus::Available ||
            row.status == DeviceStatus::NoAccess || row.status == DeviceStatus::Unsupported;
        if (!resting) row.reason = Reason::None;
    }
    return rows;
}

} // namespace md
