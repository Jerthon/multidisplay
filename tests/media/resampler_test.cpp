// Correção de relógio do áudio sem alterar o tom.
#include <cmath>
#include <numbers>
#include <vector>

#include <gtest/gtest.h>

#include "md/media/drift_resampler.hpp"

using namespace md;

namespace {

// Relação sinal-ruído de um tom depois de reamostrado, em decibéis.
double toneQuality(double frequency, double ratio) {
    DriftResampler resampler(1);
    std::vector<float> output;
    double phase = 0;
    const double step = 2 * std::numbers::pi * frequency / 48'000;
    for (int block = 0; block < 100; ++block) {
        std::vector<float> input(480);
        for (float& sample : input) {
            sample = static_cast<float>(std::sin(phase));
            phase += step;
        }
        resampler.push(input);
        std::vector<float> chunk(600);
        chunk.resize(resampler.pull(chunk, ratio));
        output.insert(output.end(), chunk.begin(), chunk.end());
    }
    // Ajusta a melhor senoide na frequência esperada; o que sobra é erro do reamostrador.
    const double expected = step * ratio;
    double s = 0;
    double c = 0;
    const std::size_t skip = 200;
    const std::size_t count = output.size() - skip;
    for (std::size_t i = 0; i < count; ++i) {
        s += output[skip + i] * std::sin(expected * static_cast<double>(i));
        c += output[skip + i] * std::cos(expected * static_cast<double>(i));
    }
    s *= 2.0 / static_cast<double>(count);
    c *= 2.0 / static_cast<double>(count);
    double error = 0;
    for (std::size_t i = 0; i < count; ++i) {
        const double ideal = s * std::sin(expected * static_cast<double>(i)) +
                             c * std::cos(expected * static_cast<double>(i));
        error += std::pow(output[skip + i] - ideal, 2);
    }
    return 10 * std::log10((s * s + c * c) / 2 / (error / static_cast<double>(count)));
}

} // namespace

TEST(DriftResampler, PreservaTonsComCorrecaoDeDeriva) {
    EXPECT_GT(toneQuality(1'000, 1.0002), 70);
    EXPECT_GT(toneQuality(10'000, 1.0002), 55);
    EXPECT_GT(toneQuality(1'000, 0.99), 65);
}

TEST(DriftResampler, ConsomeNaProporcaoPedida) {
    DriftResampler resampler(2);
    std::size_t produced = 0;
    std::vector<float> out(2000);
    for (int i = 0; i < 1000; ++i) {
        resampler.push(std::vector<float>(960, 0.5F));
        produced += resampler.pull(out, 1.01);
    }
    EXPECT_NEAR(static_cast<double>(produced), 480'000 / 1.01, 50);
}
