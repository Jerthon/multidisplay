// O macOS guarda os textos de cada aparelho no IORegistry, que se lê sem abrir nenhum.
#include "../attributes.hpp"

#include <cstdint>

#include <IOKit/IOKitLib.h>
#include <libusb.h>

#include "md/macos/cf.hpp"

namespace md {
namespace {

cf::Owned<CFTypeRef> propertyOf(io_service_t device, CFStringRef name) {
    return cf::Owned<CFTypeRef>(IORegistryEntryCreateCFProperty(device, name, nullptr, 0));
}

std::int64_t numberOf(io_service_t device, CFStringRef name) {
    const auto value = propertyOf(device, name);
    std::int64_t number = -1;
    if (value && CFGetTypeID(value.get()) == CFNumberGetTypeID()) {
        CFNumberGetValue(static_cast<CFNumberRef>(value.get()), kCFNumberSInt64Type, &number);
    }
    return number;
}

std::string textOf(io_service_t device, CFStringRef name) {
    const auto value = propertyOf(device, name);
    const bool text = value && CFGetTypeID(value.get()) == CFStringGetTypeID();
    return text ? cf::string(static_cast<CFStringRef>(value.get())) : std::string();
}

// A libusb tira o barramento do primeiro byte do lugar em que o macOS diz que o aparelho está.
bool same(io_service_t entry, libusb_device* device) {
    const auto place = static_cast<std::uint32_t>(numberOf(entry, CFSTR("locationID")));
    return place >> 24U == libusb_get_bus_number(device) &&
           numberOf(entry, CFSTR("kUSBAddress")) == libusb_get_device_address(device);
}

} // namespace

UsbAttributes attributesOf(libusb_device* device, const std::string& /*connector*/) {
    UsbAttributes found;
    io_iterator_t entries = IO_OBJECT_NULL;
    if (IOServiceGetMatchingServices(kIOMainPortDefault, IOServiceMatching("IOUSBHostDevice"),
                                     &entries) != KERN_SUCCESS) {
        return found;
    }
    while (const io_service_t entry = IOIteratorNext(entries)) {
        if (same(entry, device)) {
            found.product = textOf(entry, CFSTR("kUSBProductString"));
            found.serial = textOf(entry, CFSTR("kUSBSerialNumberString"));
        }
        IOObjectRelease(entry);
    }
    IOObjectRelease(entries);
    return found;
}

} // namespace md
