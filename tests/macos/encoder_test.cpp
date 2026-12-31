// O codificador do macOS conferido por um decodificador: o que sai dele é o que o aparelho recebe.
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include "md/macos/h264_encoder.hpp"
#include "md/media/h264.hpp"
#include "observed.hpp"
#include "simulated_media.hpp"

namespace md {
namespace {

// Componentes YUV do BT.709, como o protocolo define.
constexpr std::array<std::uint8_t, 3> kRed{63, 102, 240};
constexpr std::array<std::uint8_t, 3> kBlue{32, 240, 118};
constexpr Size kVideo{1280, 720};
constexpr std::size_t kWidth = 1280;
constexpr std::size_t kPoints = kWidth * 720;

// Uma imagem de uma cor só, na memória e com as marcas das que vêm da tela.
cf::Owned<CVPixelBufferRef> imageOf(Size size, const std::array<std::uint8_t, 3>& color) {
    const auto shared = cf::dictionary({});
    const auto attributes = cf::dictionary({{kCVPixelBufferIOSurfacePropertiesKey, shared.get()}});
    CVPixelBufferRef created = nullptr;
    CVPixelBufferCreate(
        nullptr, static_cast<std::size_t>(size.width), static_cast<std::size_t>(size.height),
        kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange, attributes.get(), &created);
    cf::Owned<CVPixelBufferRef> image(created);
    if (!image || CVPixelBufferLockBaseAddress(created, 0) != kCVReturnSuccess) return nullptr;
    for (std::size_t plane = 0; plane < 2; ++plane) {
        auto* pixels =
            static_cast<std::uint8_t*>(CVPixelBufferGetBaseAddressOfPlane(created, plane));
        const std::size_t bytes = CVPixelBufferGetBytesPerRowOfPlane(created, plane) *
                                  CVPixelBufferGetHeightOfPlane(created, plane);
        // O segundo plano traz as duas cores, uma depois da outra.
        for (std::size_t i = 0; i < bytes; ++i) pixels[i] = color[plane == 0 ? 0 : 1 + i % 2];
    }
    CVPixelBufferUnlockBaseAddress(created, 0);
    CVBufferSetAttachment(created, kCVImageBufferYCbCrMatrixKey,
                          kCVImageBufferYCbCrMatrix_ITU_R_709_2, kCVAttachmentMode_ShouldPropagate);
    return image;
}

class EncoderTest : public testing::Test, protected test::Observed {
  protected:
    void SetUp() override {
        const std::optional<VideoCodec> codec = findEncoder();
        ASSERT_TRUE(codec) << "este computador não codifica H.264";
        encoder_ =
            H264Encoder::open(*codec, {kVideo, 30, 4'000'000}, [this](H264Encoder::Frame&& frame) {
                change([&] { frames_.push_back(std::move(frame)); });
            });
        ASSERT_TRUE(encoder_);
        decoder_ = test::PictureDecoder::start(
            *codec, kVideo,
            [this](std::span<const std::uint8_t> i420) {
                picture_.assign(i420.begin(), i420.end());
                ++pictures_;
            },
            [] {});
    }

    // Leva a imagem até o outro lado. Falso quando o quadro não sai ou não pode ser decodificado.
    [[nodiscard]] bool send(const cf::Owned<CVPixelBufferRef>& image, bool keyframe = false) {
        const std::size_t count = frames_.size() + 1;
        const Micros captured{static_cast<Micros::rep>(count) * 1'000'000 / 30};
        if (!image || !encoder_->encode(image.get(), captured, keyframe) ||
            !wait([&] { return frames_.size() == count; }) || frames_.back().captured != captured ||
            !decoder_->push(frames_.back().annexB)) {
            return false;
        }
        decoder_->finish();
        return pictures_ == count;
    }

    // Perto de dois cantos e no meio.
    void expectPicture(const std::array<std::uint8_t, 3>& color) const {
        for (const double place : {0.05, 0.5, 0.95}) {
            const auto x = static_cast<std::size_t>(place * kVideo.width);
            const auto y = static_cast<std::size_t>(place * kVideo.height);
            const std::size_t chroma = kPoints + y / 2 * (kWidth / 2) + x / 2;
            EXPECT_NEAR(picture_[y * kWidth + x], color[0], 5);
            EXPECT_NEAR(picture_[chroma], color[1], 5);
            EXPECT_NEAR(picture_[chroma + kPoints / 4], color[2], 5);
        }
    }

    std::vector<H264Encoder::Frame> frames_;
    Bytes picture_; // a última, em I420
    std::atomic<std::size_t> pictures_{0};
    std::unique_ptr<test::PictureDecoder> decoder_;
    std::unique_ptr<H264Encoder> encoder_;
};

TEST_F(EncoderTest, SoOPrimeiroQuadroEOsPedidosDispensamOsAnteriores) {
    const auto image = imageOf(kVideo, kRed);
    for (int i = 0; i < 40; ++i) ASSERT_TRUE(send(image, i == 0 || i == 30)) << "quadro " << i;
    for (std::size_t i = 0; i < frames_.size(); ++i) {
        const bool asked = i == 0 || i == 30;
        EXPECT_EQ(frames_[i].keyframe, asked) << "quadro " << i;
        EXPECT_EQ(h264::startsSequence(frames_[i].annexB), asked) << "quadro " << i;
    }
}

// Nos outros perfis, muitos aparelhos seguram cada imagem à espera das seguintes.
TEST_F(EncoderTest, UsaOPerfilBaseline) {
    ASSERT_TRUE(send(imageOf(kVideo, kRed), true));
    int profile = 0;
    h264::forEachNal(frames_[0].annexB, [&](BytesView nal) {
        if (h264::nalType(nal[0]) == h264::kSps && nal.size() > 1) profile = nal[1];
    });
    EXPECT_EQ(profile, 66);
}

TEST_F(EncoderTest, AsCoresChegamIguaisMesmoComOutraTaxa) {
    const auto red = imageOf(kVideo, kRed);
    const auto blue = imageOf(kVideo, kBlue);
    for (int i = 0; i < 5; ++i) ASSERT_TRUE(send(red, i == 0));
    expectPicture(kRed);
    encoder_->setRate(1'500'000, 15);
    for (int i = 0; i < 5; ++i) ASSERT_TRUE(send(blue));
    expectPicture(kBlue);
}

// Acontece por um instante, quando a tela muda de tamanho antes da captura.
TEST_F(EncoderTest, UmaImagemDeOutroTamanhoPreencheOVideo) {
    const auto small = imageOf({640, 480}, kRed);
    for (int i = 0; i < 5; ++i) ASSERT_TRUE(send(small, i == 0));
    expectPicture(kRed);
}

} // namespace
} // namespace md
