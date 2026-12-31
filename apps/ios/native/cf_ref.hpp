// Objeto do Core Foundation com dono. A ARC só cuida dos objetos do Objective-C.
#pragma once

#include <memory>
#include <type_traits>

#include <CoreFoundation/CoreFoundation.h>

namespace md::ios {

struct CfRelease {
    void operator()(CFTypeRef value) const { CFRelease(value); }
};

// `Ref` é o tipo que a Apple nomeia, como CMSampleBufferRef.
template <class Ref>
using CfRef = std::unique_ptr<std::remove_pointer_t<Ref>, CfRelease>;

} // namespace md::ios
