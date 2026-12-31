#include "md/usb/usb_host.hpp"

namespace md {

std::string_view toString(CableState state) {
    switch (state) {
    case CableState::Found: return "found";
    case CableState::Switching: return "switching";
    case CableState::WaitingApp: return "waiting_app";
    case CableState::Connected: return "connected";
    case CableState::NoAccess: return "no_access";
    case CableState::Unsupported: return "unsupported";
    }
    return "found";
}

} // namespace md
