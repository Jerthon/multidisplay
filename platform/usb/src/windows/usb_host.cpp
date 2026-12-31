// No Windows não há cabo direto: a libusb só alcançaria o aparelho com um driver próprio, assinado pela
// Microsoft. O cabo serve pela rede que o próprio aparelho cria nele, e o computador a oferece entre as
// outras.
#include "md/usb/usb_host.hpp"

namespace md {

struct UsbHost::Slot {};

UsbHost::UsbHost(Events events, std::string salt)
    : events_(std::move(events)), salt_(std::move(salt)) {}
UsbHost::~UsbHost() = default;

bool UsbHost::available() const {
    return false;
}

void UsbHost::connect(const std::string& /*id*/) {}
void UsbHost::connectFirst() {}
void UsbHost::cancel(const std::string& /*id*/) {}
void UsbHost::cancelFirst() {}
void UsbHost::recall(std::vector<CableDevice> /*devices*/) {}
void UsbHost::setAutomatic(std::set<std::string> /*marks*/) {}

} // namespace md
