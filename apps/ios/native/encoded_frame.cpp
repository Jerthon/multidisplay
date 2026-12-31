#include "encoded_frame.hpp"

#include <cstddef>
#include <cstdint>
#include <vector>

#include "avcc.hpp"

namespace md::ios {
namespace {

// Parâmetros que o codificador deixa fora dos quadros, e quantos bytes guardam o tamanho de cada unidade.
struct Format {
    std::vector<Bytes> parameters;
    int lengthSize = 4;
};

Format describe(CMVideoFormatDescriptionRef description) {
    Format format;
    std::size_t count = 0;
    if (CMVideoFormatDescriptionGetH264ParameterSetAtIndex(description, 0, nullptr, nullptr, &count,
                                                           &format.lengthSize) != noErr) {
        return format;
    }
    for (std::size_t i = 0; i < count; ++i) {
        const std::uint8_t* data = nullptr;
        std::size_t size = 0;
        if (CMVideoFormatDescriptionGetH264ParameterSetAtIndex(description, i, &data, &size,
                                                               nullptr, nullptr) == noErr) {
            format.parameters.emplace_back(data, data + size);
        }
    }
    return format;
}

bool isKeyframe(CMSampleBufferRef sample) {
    const CFArrayRef all = CMSampleBufferGetSampleAttachmentsArray(sample, false);
    if (all == nullptr || CFArrayGetCount(all) == 0) return true;
    const auto attachments = static_cast<CFDictionaryRef>(CFArrayGetValueAtIndex(all, 0));
    return CFDictionaryGetValue(attachments, kCMSampleAttachmentKey_NotSync) != kCFBooleanTrue;
}

} // namespace

EncodedFrame readFrame(CMSampleBufferRef sample) {
    const CMBlockBufferRef data = CMSampleBufferGetDataBuffer(sample);
    const CMVideoFormatDescriptionRef description = CMSampleBufferGetFormatDescription(sample);
    if (data == nullptr || description == nullptr) return {};
    Bytes units(CMBlockBufferGetDataLength(data));
    if (units.empty() ||
        CMBlockBufferCopyDataBytes(data, 0, units.size(), units.data()) != kCMBlockBufferNoErr) {
        return {};
    }
    const bool keyframe = isKeyframe(sample);
    Format format = describe(description);
    // Quem começa a receber pelo meio precisa dos parâmetros em todo quadro de referência, e só neles.
    if (!keyframe) format.parameters.clear();
    return {toAnnexB(units, static_cast<std::size_t>(format.lengthSize), format.parameters),
            keyframe};
}

} // namespace md::ios
