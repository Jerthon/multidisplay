// Opus: o som volta com a mesma energia e pacotes inválidos são recusados.
#include <cmath>
#include <numbers>
#include <vector>

#include <gtest/gtest.h>

#include "md/media/opus_codec.hpp"

using namespace md;

TEST(Opus, IdaEVoltaPreservaEnergia) {
    OpusFrameEncoder encoder(AudioPurpose::Playback);
    OpusFrameDecoder decoder(2);
    ASSERT_TRUE(encoder.valid());
    std::vector<float> input(960);
    std::vector<float> output(960);
    double energy = 0;
    for (int block = 0; block < 50; ++block) {
        for (int i = 0; i < 480; ++i) {
            const auto v = static_cast<float>(
                0.5 * std::sin(2 * std::numbers::pi * 440 * (block * 480 + i) / 48'000));
            input[static_cast<std::size_t>(i) * 2] = v;
            input[static_cast<std::size_t>(i) * 2 + 1] = v;
        }
        const Bytes packet = encoder.encode(input);
        ASSERT_FALSE(packet.empty());
        ASSERT_LT(packet.size(), 400U);
        ASSERT_TRUE(decoder.decode(packet, output));
        if (block > 10) {
            for (const float v : output) energy += v * v;
        }
    }
    EXPECT_NEAR(std::sqrt(energy / (39 * 960)), 0.5 / std::numbers::sqrt2, 0.02);
}

TEST(Opus, RejeitaDuracaoDiferenteEPacotesInvalidos) {
    OpusFrameDecoder decoder(1);
    std::vector<float> out(480);
    EXPECT_FALSE(decoder.decode({}, out));
    // Primeiro byte 0x1B declara 60 ms: caberia estourar o buffer se fosse aceito.
    EXPECT_FALSE(decoder.decode(Bytes{0x1B, 0x3F, 0, 0}, out));
    OpusFrameEncoder encoder(AudioPurpose::Voice);
    EXPECT_TRUE(encoder.encode(std::vector<float>(100)).empty());
}
