#include "md/windows/media_foundation.hpp"

#include <algorithm>
#include <array>
#include <memory>

#include <codecapi.h>

#include "md/core/log.hpp"
#include "md/windows/win32.hpp"

namespace md::win {
namespace {

template <class Function>
void find(HMODULE library, const char* name, Function& function) {
    function = reinterpret_cast<Function>(reinterpret_cast<void*>(::GetProcAddress(library, name)));
}

const MFT_REGISTER_TYPE_INFO kImage{MFMediaType_Video, MFVideoFormat_NV12};
const MFT_REGISTER_TYPE_INFO kVideo{MFMediaType_Video, MFVideoFormat_H264};

// Os codecs registrados no Windows, do mais para o menos indicado por ele.
std::vector<Com<IMFActivate>> registered(bool encoder, UINT32 flags) {
    const MediaFoundation* const library = MediaFoundation::get();
    IMFActivate** list = nullptr;
    UINT32 count = 0;
    if (library == nullptr || FAILED(library->findTransforms(
                                  encoder ? MFT_CATEGORY_VIDEO_ENCODER : MFT_CATEGORY_VIDEO_DECODER,
                                  flags | MFT_ENUM_FLAG_SORTANDFILTER, encoder ? &kImage : &kVideo,
                                  encoder ? &kVideo : &kImage, &list, &count))) {
        return {};
    }
    std::vector<Com<IMFActivate>> result(count);
    for (UINT32 i = 0; i < count; ++i) result[i].Attach(list[i]);
    ::CoTaskMemFree(list);
    return result;
}

std::vector<VideoCodec> described(bool encoder, UINT32 flags) {
    std::vector<VideoCodec> result;
    for (const Com<IMFActivate>& each : registered(encoder, flags)) {
        VideoCodec codec;
        codec.hardware = (flags & MFT_ENUM_FLAG_HARDWARE) != 0;
        if (FAILED(each->GetGUID(MFT_TRANSFORM_CLSID_Attribute, &codec.id))) continue;
        wchar_t* name = nullptr;
        UINT32 length = 0;
        if (SUCCEEDED(each->GetAllocatedString(MFT_FRIENDLY_NAME_Attribute, &name, &length))) {
            codec.label = narrow({name, length});
        }
        ::CoTaskMemFree(name);
        if (codec.label.empty()) codec.label = "Codec H.264 do Windows";
        result.push_back(std::move(codec));
    }
    return result;
}

} // namespace

const MediaFoundation* MediaFoundation::get() {
    static const std::unique_ptr<const MediaFoundation> loaded = [] {
        enterCom();
        auto found = std::make_unique<MediaFoundation>();
        HMODULE library = ::LoadLibraryExW(L"mfplat.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (library != nullptr) {
            find(library, "MFStartup", found->startup);
            find(library, "MFCreateMediaType", found->createType);
            find(library, "MFCreateSample", found->createSample);
            find(library, "MFCreateMemoryBuffer", found->createBuffer);
            find(library, "MFCreateVideoSampleAllocatorEx", found->createAllocator);
            find(library, "MFTEnumEx", found->findTransforms);
        }
        const bool complete = found->startup != nullptr && found->createType != nullptr &&
                              found->createSample != nullptr && found->createBuffer != nullptr &&
                              found->createAllocator != nullptr && found->findTransforms != nullptr;
        if (!complete || FAILED(found->startup(MF_VERSION, MFSTARTUP_LITE))) {
            log::error("vídeo", "este Windows não tem o Media Foundation");
            found.reset();
        }
        return found;
    }();
    return loaded.get();
}

std::vector<VideoCodec> encoders() {
    std::vector<VideoCodec> result = described(true, MFT_ENUM_FLAG_HARDWARE);
    std::ranges::move(described(true, MFT_ENUM_FLAG_SYNCMFT), std::back_inserter(result));
    return result;
}

// O da própria Microsoft basta para a câmera, e o atraso dele não depende da placa de vídeo.
std::optional<VideoCodec> decoder() {
    std::vector<VideoCodec> found = described(false, MFT_ENUM_FLAG_SYNCMFT);
    if (found.empty()) return std::nullopt;
    return std::move(found.front());
}

Com<IMFTransform> create(const VideoCodec& codec, bool encoder) {
    const UINT32 flags = codec.hardware ? MFT_ENUM_FLAG_HARDWARE : MFT_ENUM_FLAG_SYNCMFT;
    for (const Com<IMFActivate>& each : registered(encoder, flags)) {
        GUID id{};
        Com<IMFTransform> transform;
        if (SUCCEEDED(each->GetGUID(MFT_TRANSFORM_CLSID_Attribute, &id)) && id == codec.id &&
            SUCCEEDED(each->ActivateObject(IID_PPV_ARGS(transform.GetAddressOf())))) {
            return transform;
        }
    }
    return nullptr;
}

void describeColors(IMFMediaType* type) {
    type->SetUINT32(MF_MT_VIDEO_PRIMARIES, MFVideoPrimaries_BT709);
    type->SetUINT32(MF_MT_TRANSFER_FUNCTION, MFVideoTransFunc_709);
    type->SetUINT32(MF_MT_YUV_MATRIX, MFVideoTransferMatrix_BT709);
    type->SetUINT32(MF_MT_VIDEO_NOMINAL_RANGE, MFNominalRange_16_235);
}

Com<IMFMediaType> imageType(Size size, std::int32_t fps) {
    Com<IMFMediaType> type;
    if (FAILED(MediaFoundation::get()->createType(type.GetAddressOf()))) return nullptr;
    type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    type->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12);
    MFSetAttributeSize(type.Get(), MF_MT_FRAME_SIZE, static_cast<UINT32>(size.width),
                       static_cast<UINT32>(size.height));
    MFSetAttributeRatio(type.Get(), MF_MT_FRAME_RATE, static_cast<UINT32>(fps), 1);
    MFSetAttributeRatio(type.Get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
    type->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
    describeColors(type.Get());
    return type;
}

MappedImage::MappedImage(IMFSample* sample, Size size, std::int32_t height) {
    if (FAILED(sample->ConvertToContiguousBuffer(buffer_.GetAddressOf()))) return;
    BYTE* data = nullptr;
    LONG stride = size.width;
    if (SUCCEEDED(buffer_.As(&planar_))) {
        if (FAILED(planar_->Lock2D(&data, &stride))) {
            planar_.Reset();
            return;
        }
    } else {
        DWORD length = 0;
        if (FAILED(buffer_->Lock(&data, nullptr, &length))) return;
    }
    // Só imagens de cabeça para cima têm as cores depois do brilho.
    if (stride < size.width) return;
    image_ = {data, data + static_cast<std::size_t>(stride) * static_cast<std::size_t>(height),
              static_cast<std::size_t>(stride), size};
}

MappedImage::~MappedImage() {
    if (planar_) {
        planar_->Unlock2D();
    } else if (buffer_ && valid()) {
        buffer_->Unlock();
    }
}

Bytes contentOf(IMFSample* sample) {
    Com<IMFMediaBuffer> buffer;
    BYTE* data = nullptr;
    DWORD length = 0;
    if (FAILED(sample->ConvertToContiguousBuffer(buffer.GetAddressOf())) ||
        FAILED(buffer->Lock(&data, nullptr, &length))) {
        return {};
    }
    Bytes content(data, data + length);
    buffer->Unlock();
    return content;
}

} // namespace md::win
