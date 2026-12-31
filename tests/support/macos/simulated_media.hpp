// O vídeo do aparelho simulado com os codecs do macOS.
#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <utility>
#include <vector>

#include <CoreMedia/CoreMedia.h>
#include <CoreVideo/CoreVideo.h>
#include <VideoToolbox/VideoToolbox.h>

#include "md/core/bytes.hpp"
#include "md/core/viewport.hpp"
#include "md/macos/cf.hpp"
#include "md/macos/h264_encoder.hpp"
#include "md/media/h264.hpp"
#include "md/media/pixels.hpp"

namespace md::test {

// Entrega cada imagem em I420, ajustada ao tamanho pedido. Uma thread por vez.
class PictureDecoder {
  public:
    // Chamado em uma thread do sistema.
    using Frame = std::function<void(std::span<const std::uint8_t> i420)>;

    // O macOS escolhe o decodificador sozinho.
    [[nodiscard]] static std::unique_ptr<PictureDecoder>
    start(const VideoCodec& /*codec*/, Size output, Frame frame, std::function<void()> /*failed*/) {
        return std::unique_ptr<PictureDecoder>(new PictureDecoder(output, std::move(frame)));
    }
    ~PictureDecoder() { close(); }
    PictureDecoder(const PictureDecoder&) = delete;
    PictureDecoder& operator=(const PictureDecoder&) = delete;

    // Não espera pela imagem. Falso quando o quadro não pode ser decodificado.
    bool push(BytesView annexB) {
        std::vector<Bytes> parameters;
        Bytes units; // o macOS quer o tamanho antes de cada unidade, e não um código de início
        ByteWriter writer(units);
        h264::forEachNal(annexB, [&](BytesView nal) {
            const std::uint8_t type = h264::nalType(nal.front());
            if (type == h264::kSps || type == h264::kPps) {
                parameters.emplace_back(nal.begin(), nal.end());
                return;
            }
            writer.u32(static_cast<std::uint32_t>(nal.size()));
            writer.bytes(nal);
        });
        if (parameters.size() == 2 && parameters != parameters_) open(std::move(parameters));
        return session_ && decode(units);
    }

    // Espera as imagens que ainda não saíram.
    void finish() {
        if (session_) VTDecompressionSessionWaitForAsynchronousFrames(session_.get());
    }

  private:
    PictureDecoder(Size output, Frame frame) : output_(output), frame_(std::move(frame)) {}

    void open(std::vector<Bytes> parameters) {
        close();
        parameters_ = std::move(parameters);
        const std::array<const std::uint8_t*, 2> pointers{parameters_[0].data(),
                                                          parameters_[1].data()};
        const std::array<std::size_t, 2> sizes{parameters_[0].size(), parameters_[1].size()};
        CMFormatDescriptionRef format = nullptr;
        if (CMVideoFormatDescriptionCreateFromH264ParameterSets(
                nullptr, pointers.size(), pointers.data(), sizes.data(), 4, &format) != noErr) {
            return;
        }
        format_.reset(format);
        const auto type =
            cf::number(static_cast<std::int32_t>(kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange));
        const auto wanted = cf::dictionary({{kCVPixelBufferPixelFormatTypeKey, type.get()}});
        const VTDecompressionOutputCallbackRecord output{decoded, this};
        VTDecompressionSessionRef session = nullptr;
        if (VTDecompressionSessionCreate(nullptr, format, nullptr, wanted.get(), &output,
                                         &session) == noErr) {
            session_.reset(session);
        }
    }

    void close() {
        if (!session_) return;
        finish();
        VTDecompressionSessionInvalidate(session_.get());
        session_.reset();
    }

    [[nodiscard]] bool decode(const Bytes& units) const {
        const std::size_t size = units.size();
        CMBlockBufferRef memory = nullptr;
        CMBlockBufferCreateWithMemoryBlock(nullptr, nullptr, size, nullptr, nullptr, 0, size,
                                           kCMBlockBufferAssureMemoryNowFlag, &memory);
        const cf::Owned<CMBlockBufferRef> block(memory);
        if (!block || CMBlockBufferReplaceDataBytes(units.data(), memory, 0, size) != noErr) {
            return false;
        }
        CMSampleBufferRef created = nullptr;
        CMSampleBufferCreateReady(nullptr, memory, format_.get(), 1, 0, nullptr, 1, &size,
                                  &created);
        const cf::Owned<CMSampleBufferRef> sample(created);
        return sample &&
               VTDecompressionSessionDecodeFrame(session_.get(), created,
                                                 kVTDecodeFrame_EnableAsynchronousDecompression,
                                                 nullptr, nullptr) == noErr;
    }

    static void decoded(void* self, void* /*mark*/, OSStatus status, VTDecodeInfoFlags /*flags*/,
                        CVImageBufferRef image, CMTime /*moment*/, CMTime /*duration*/) {
        if (status == noErr && image != nullptr) {
            static_cast<const PictureDecoder*>(self)->show(image);
        }
    }

    void show(CVPixelBufferRef image) const {
        if (CVPixelBufferLockBaseAddress(image, kCVPixelBufferLock_ReadOnly) != kCVReturnSuccess) {
            return;
        }
        const std::size_t width = CVPixelBufferGetWidth(image);
        const Size size{static_cast<std::int32_t>(width),
                        static_cast<std::int32_t>(CVPixelBufferGetHeight(image))};
        Bytes whole(pixels::Nv12::bytes(size));
        auto next = whole.begin();
        for (std::size_t plane = 0; plane < 2; ++plane) {
            const auto* lines =
                static_cast<const std::uint8_t*>(CVPixelBufferGetBaseAddressOfPlane(image, plane));
            // Cada plano pode ter a própria folga no fim das linhas.
            const std::size_t stride = CVPixelBufferGetBytesPerRowOfPlane(image, plane);
            for (std::size_t y = 0; y < CVPixelBufferGetHeightOfPlane(image, plane); ++y) {
                next = std::copy_n(lines + y * stride, width, next);
            }
        }
        CVPixelBufferUnlockBaseAddress(image, kCVPixelBufferLock_ReadOnly);

        Bytes fitted(pixels::Nv12::bytes(output_));
        pixels::fit(pixels::Nv12::over(whole, size), Rotation::None,
                    pixels::Nv12::over(fitted, output_));
        // No I420, cada cor fica em um plano só dela.
        const std::size_t points = fitted.size() / 3 * 2;
        Bytes i420 = fitted;
        for (std::size_t i = 0; i < points / 4; ++i) {
            i420[points + i] = fitted[points + 2 * i];
            i420[points + points / 4 + i] = fitted[points + 2 * i + 1];
        }
        frame_(i420);
    }

    const Size output_;
    const Frame frame_;
    std::vector<Bytes> parameters_;
    cf::Owned<CMFormatDescriptionRef> format_;
    cf::Owned<VTDecompressionSessionRef> session_;
};

// O Mac não oferece a câmera do aparelho, que por isso não filma.
inline Bytes redFrame() {
    return {};
}

} // namespace md::test
