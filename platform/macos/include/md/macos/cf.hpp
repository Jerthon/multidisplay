// Objetos do CoreFoundation que se soltam sozinhos, e as conversões que todo o código do Mac usa.
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <memory>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

#include <CoreFoundation/CoreFoundation.h>

namespace md::cf {

struct Release {
    void operator()(CFTypeRef object) const { CFRelease(object); }
};
// Para o que vem de uma função com Create ou Copy no nome, que quem chama precisa soltar.
template <class Ref>
using Owned = std::unique_ptr<std::remove_pointer_t<Ref>, Release>;

[[nodiscard]] inline Owned<CFStringRef> text(const std::string& value) {
    return Owned<CFStringRef>(
        CFStringCreateWithBytes(nullptr, reinterpret_cast<const UInt8*>(value.data()),
                                static_cast<CFIndex>(value.size()), kCFStringEncodingUTF8, false));
}

[[nodiscard]] inline std::string string(CFStringRef value) {
    if (value == nullptr) return {};
    const CFIndex limit =
        CFStringGetMaximumSizeForEncoding(CFStringGetLength(value), kCFStringEncodingUTF8) + 1;
    std::string result(static_cast<std::size_t>(limit), '\0');
    if (!CFStringGetCString(value, result.data(), limit, kCFStringEncodingUTF8)) return {};
    result.resize(std::strlen(result.c_str()));
    return result;
}

[[nodiscard]] inline Owned<CFNumberRef> number(std::int32_t value) {
    return Owned<CFNumberRef>(CFNumberCreate(nullptr, kCFNumberSInt32Type, &value));
}
[[nodiscard]] inline Owned<CFNumberRef> number(double value) {
    return Owned<CFNumberRef>(CFNumberCreate(nullptr, kCFNumberDoubleType, &value));
}

[[nodiscard]] inline Owned<CFDictionaryRef>
dictionary(std::initializer_list<std::pair<CFTypeRef, CFTypeRef>> entries) {
    std::vector<CFTypeRef> keys;
    std::vector<CFTypeRef> values;
    for (const auto& [key, value] : entries) {
        keys.push_back(key);
        values.push_back(value);
    }
    return Owned<CFDictionaryRef>(
        CFDictionaryCreate(nullptr, keys.data(), values.data(), static_cast<CFIndex>(keys.size()),
                           &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks));
}

} // namespace md::cf
