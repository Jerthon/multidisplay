#include "../attributes.hpp"

#include <format>
#include <fstream>

namespace md {

UsbAttributes attributesOf(libusb_device* /*device*/, const std::string& connector) {
    const auto read = [&connector](const char* name) {
        std::ifstream file(std::format("/sys/bus/usb/devices/{}/{}", connector, name));
        std::string text;
        std::getline(file, text);
        return text;
    };
    return {read("devnum"), read("product"), read("serial")};
}

} // namespace md
