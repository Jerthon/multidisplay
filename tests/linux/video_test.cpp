// Decodificação da câmera com vídeo H.264 de verdade, sem precisar de sessão gráfica.
#include <array>
#include <cstdlib>
#include <format>

#include <gst/app/gstappsink.h>
#include <gst/gst.h>
#include <gtest/gtest.h>

#include "md/linux/video.hpp"
#include "observed.hpp"

using namespace md;
using namespace md::test;

namespace {

// Alguns quadros de uma cor só, como sairiam do codificador do aparelho.
std::vector<Bytes> encode(Size size, const char* color) {
    gst_init(nullptr, nullptr);
    GstElement* pipeline = gst_parse_launch(
        std::format("videotestsrc num-buffers=5 pattern={} "
                    "! video/x-raw,format=I420,width={},height={},framerate=30/1,colorimetry=bt709 "
                    "! openh264enc ! h264parse config-interval=-1 "
                    "! video/x-h264,stream-format=byte-stream,alignment=au ! appsink name=sink",
                    color, size.width, size.height)
            .c_str(),
        nullptr);
    GstElement* sink = gst_bin_get_by_name(GST_BIN(pipeline), "sink");
    gst_element_set_state(pipeline, GST_STATE_PLAYING);
    std::vector<Bytes> frames;
    while (GstSample* sample = gst_app_sink_pull_sample(GST_APP_SINK(sink))) {
        GstMapInfo map;
        GstBuffer* buffer = gst_sample_get_buffer(sample);
        if (gst_buffer_map(buffer, &map, GST_MAP_READ)) {
            frames.emplace_back(map.data, map.data + map.size);
            gst_buffer_unmap(buffer, &map);
        }
        gst_sample_unref(sample);
    }
    gst_element_set_state(pipeline, GST_STATE_NULL);
    gst_object_unref(sink);
    gst_object_unref(pipeline);
    return frames;
}

struct Picture : Observed {
    explicit Picture(Size s) : size(s) {}
    void take(std::span<const std::uint8_t> frame) {
        change([&] {
            data.assign(frame.begin(), frame.end());
            ++count;
        });
    }
    // Componentes YUV em uma posição relativa da imagem.
    [[nodiscard]] std::array<int, 3> at(double x, double y) const {
        const auto w = static_cast<std::size_t>(size.width);
        const auto h = static_cast<std::size_t>(size.height);
        const auto column = static_cast<std::size_t>(x * size.width);
        const auto row = static_cast<std::size_t>(y * size.height);
        const std::size_t chroma = row / 2 * (w / 2) + column / 2;
        return {data[row * w + column], data[w * h + chroma], data[w * h * 5 / 4 + chroma]};
    }

    Size size;
    Bytes data;
    int count = 0;
};

bool near(const std::array<int, 3>& color, const std::array<int, 3>& expected) {
    for (std::size_t i = 0; i < color.size(); ++i) {
        if (std::abs(color[i] - expected[i]) > 6) return false;
    }
    return true;
}

// Valores BT.709 em faixa limitada.
constexpr std::array<int, 3> kRed{63, 102, 240};
constexpr std::array<int, 3> kBlack{16, 128, 128};

} // namespace

// Um ajuste que o elemento não conhece só apareceria na hora de mostrar a tela.
TEST(FindEncoder, OEscolhidoAceitaOsPropriosAjustes) {
    const auto codec = findEncoder();
    ASSERT_TRUE(codec);
    EXPECT_FALSE(codec->label.empty());
}

// Uma placa que reinicia, por exemplo, para a imagem de vez.
TEST(CameraDecoder, FalhaNoMeioDoVideoEAvisada) {
    auto codec = findDecoder();
    ASSERT_TRUE(codec);
    codec->element = "identity error-after=3 ! " + codec->element;
    Observed seen;
    bool failed = false;
    const auto decoder = CameraDecoder::start(
        *codec, {640, 360}, [](std::span<const std::uint8_t>) {},
        [&] { seen.change([&] { failed = true; }); });
    ASSERT_TRUE(decoder);
    for (const Bytes& frame : encode({1280, 720}, "red")) decoder->push(frame);
    EXPECT_TRUE(seen.wait([&] { return failed; }));
}

// Sem o padrão gravado no vídeo, o GStreamer suporia BT.601 abaixo de 720 linhas.
TEST(CameraDecoder, CorNaoMudaComAResolucao) {
    const auto codec = findDecoder();
    ASSERT_TRUE(codec);
    for (const Size size : {Size{1280, 720}, Size{960, 540}}) {
        Picture picture{{640, 360}};
        const auto decoder = CameraDecoder::start(
            *codec, picture.size, [&](std::span<const std::uint8_t> f) { picture.take(f); }, [] {});
        ASSERT_TRUE(decoder);
        for (const Bytes& frame : encode(size, "red")) decoder->push(frame);
        ASSERT_TRUE(picture.wait([&] { return picture.count >= 3; }));
        EXPECT_TRUE(near(picture.at(0.5, 0.5), kRed)) << size.height;
    }
}

TEST(CameraDecoder, ImagemEmPeGanhaMargensEmVezDeEsticar) {
    const auto codec = findDecoder();
    ASSERT_TRUE(codec);
    Picture picture{{640, 360}};
    const auto decoder = CameraDecoder::start(
        *codec, picture.size, [&](std::span<const std::uint8_t> f) { picture.take(f); }, [] {});
    ASSERT_TRUE(decoder);
    decoder->setRotation(Rotation::Quarter);
    for (const Bytes& frame : encode({1280, 720}, "red")) decoder->push(frame);
    ASSERT_TRUE(picture.wait([&] { return picture.count >= 3; }));
    EXPECT_TRUE(near(picture.at(0.5, 0.5), kRed));
    EXPECT_TRUE(near(picture.at(0.1, 0.5), kBlack));
    EXPECT_TRUE(near(picture.at(0.9, 0.5), kBlack));
}
