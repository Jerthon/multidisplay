// Espera adaptável do áudio sob perda, oscilação e relógios diferentes.
#include <algorithm>
#include <cmath>
#include <deque>
#include <numbers>
#include <random>
#include <vector>

#include <gtest/gtest.h>

#include "md/media/audio_receiver.hpp"

using namespace md;

namespace {

// Remetente, rede e placa de som simulados, cada um com o próprio relógio.
class AudioSimulation {
  public:
    double loss = 0;
    double jitterMs = 0;
    double drift = 0;       // quanto o relógio de quem reproduz corre a mais
    double senderDrift = 0; // quanto o relógio de quem captura corre a menos
    double stallMs = 0;     // a cada segundo, a captura trava por este tempo e depois entrega tudo
    bool paused = false;    // nenhum programa toca
    bool silentSource = false;

    void run(double seconds) {
        const double end = now + seconds * 1e6;
        while (now < end) {
            now += 100;
            while (nextSend <= now) {
                sendBlock();
                nextSend += 10'000 * (1.0 + senderDrift);
            }
            for (auto it = flying.begin(); it != flying.end();) {
                if (it->first <= now) {
                    receiver.push(it->second, Micros{static_cast<Micros::rep>(now)});
                    it = flying.erase(it);
                } else {
                    ++it;
                }
            }
            while (nextPlay <= now) {
                playBlock();
                nextPlay += 5'333.33 * (1.0 - drift);
            }
        }
    }

    AudioReceiver receiver{1};
    double now = 1e6;
    std::vector<float> played;
    int silentBlocks = 0;
    double worstLevelMs = 0;

  private:
    void sendBlock() {
        if (paused) return;
        std::vector<float> block(480);
        for (float& sample : block) {
            sample = silentSource ? 0.0F : static_cast<float>(0.4 * std::sin(phase));
            phase += 2 * std::numbers::pi * 300 / 48'000;
        }
        Message message;
        message.stream = StreamId::Microphone;
        message.sequence = sequence++;
        const double intoSecond = std::fmod(now, 1e6);
        const double ready = now + std::max(0.0, stallMs * 1000 - intoSecond);
        // Quem captura só sabe a hora em que o áudio chegou a ele.
        message.captureUs = static_cast<std::uint64_t>(ready + 9e9);
        message.payload = encoder.encode(block);
        if (std::uniform_real_distribution<>(0, 1)(random) < loss) return;
        const double delay = 2'000 + std::exponential_distribution<>(1)(random) * jitterMs * 1000;
        flying.emplace_back(ready + delay, std::move(message));
    }
    void playBlock() {
        std::vector<float> out(256);
        if (!receiver.pull(out, Micros{static_cast<Micros::rep>(now)})) ++silentBlocks;
        played.insert(played.end(), out.begin(), out.end());
        worstLevelMs = std::max(worstLevelMs, receiver.stats().levelMs);
    }

    OpusFrameEncoder encoder{AudioPurpose::Voice};
    std::mt19937 random{5};
    std::deque<std::pair<double, Message>> flying;
    std::uint32_t sequence = 1000;
    double nextSend = 1e6;
    double nextPlay = 1e6;
    double phase = 0;
};

// Maior trecho sem som, em milissegundos.
double longestGapMs(const std::vector<float>& samples, std::size_t from) {
    std::size_t longest = 0;
    std::size_t current = 0;
    for (std::size_t i = from; i < samples.size(); ++i) {
        current = std::abs(samples[i]) < 0.005 ? current + 1 : 0;
        longest = std::max(longest, current);
    }
    return static_cast<double>(longest) / 48.0;
}

} // namespace

TEST(AudioReceiver, RedeBoaTocaSemFalhasEComPoucoAtraso) {
    AudioSimulation sim;
    sim.run(10);
    EXPECT_LT(longestGapMs(sim.played, 48'000), 2.0);
    EXPECT_LT(sim.receiver.stats().levelMs, 45);
    EXPECT_EQ(sim.receiver.stats().late, 0U);
}

TEST(AudioReceiver, PerdaEOscilacaoFicamAbaixoDoLimiteDoPrd) {
    AudioSimulation sim;
    sim.loss = 0.02;
    sim.jitterMs = 6;
    sim.run(60);
    // Seção 8.2: nenhuma interrupção acima de 40 ms.
    EXPECT_LT(longestGapMs(sim.played, 48'000), 40);
    EXPECT_LT(sim.receiver.stats().targetMs, 90);
}

// Relógios adiantados e atrasados. São casos separados porque cada um simula minutos de áudio.
class AudioReceiverClock : public testing::TestWithParam<double> {};
INSTANTIATE_TEST_SUITE_P(Sentidos, AudioReceiverClock, testing::Values(1.0, -1.0));

TEST_P(AudioReceiverClock, DerivaNaoAcumulaAtraso) {
    AudioSimulation sim;
    sim.drift = 300e-6 * GetParam();
    sim.run(120);
    EXPECT_LT(longestGapMs(sim.played, 48'000), 5);
    // Sem correção, 300 ppm somariam 36 ms em dois minutos.
    EXPECT_NEAR(sim.receiver.stats().levelMs, sim.receiver.stats().targetMs, 20);
}

TEST(AudioReceiver, CapturaIrregularAumentaAEsperaEmVezDeDisfarcarSempre) {
    AudioSimulation sim;
    sim.stallMs = 35;
    sim.run(15);
    const auto learning = sim.receiver.stats().concealed;
    sim.run(45);
    EXPECT_LE(sim.receiver.stats().concealed - learning, 2U);
    EXPECT_LT(sim.receiver.stats().targetMs, 70);
}

TEST(AudioReceiver, PausaDoProgramaNaoContaComoOscilacao) {
    AudioSimulation sim;
    sim.run(5);
    sim.paused = true;
    sim.run(3);
    sim.paused = false;
    sim.run(5);
    EXPECT_LT(sim.receiver.stats().targetMs, 30);
    EXPECT_LT(sim.receiver.stats().levelMs, 45);
}

TEST_P(AudioReceiverClock, DerivaDeQuemCapturaNaoContaComoOscilacao) {
    AudioSimulation sim;
    sim.senderDrift = 500e-6 * GetParam();
    sim.run(200); // a diferença acumulada chega a 100 ms
    EXPECT_LT(sim.receiver.stats().targetMs, 30);
    EXPECT_LT(longestGapMs(sim.played, 48'000), 5);
}

TEST(AudioReceiver, RajadaRepresadaEDescartadaEmVezDeAtrasarTudo) {
    AudioSimulation sim;
    sim.run(2);
    sim.jitterMs = 150;
    sim.run(1);
    sim.jitterMs = 0;
    sim.run(20);
    EXPECT_LT(sim.receiver.stats().levelMs, 150);
}

TEST(AudioReceiver, AudioAntigoNuncaChegaAQuemAbreODispositivoDepois) {
    AudioReceiver receiver(1);
    OpusFrameEncoder encoder(AudioPurpose::Voice);
    const std::vector<float> loud(480, 0.5F);
    Micros now{1'000'000};
    // Fala enviada sem ninguém ouvindo.
    for (std::uint32_t i = 0; i < 100; ++i, now += Micros{10'000}) {
        Message message;
        message.sequence = i;
        message.captureUs = static_cast<std::uint64_t>(now.count());
        message.payload = encoder.encode(loud);
        receiver.push(message, now);
    }
    now += Micros{60'000'000};
    std::vector<float> out(4800, 1.0F);
    EXPECT_FALSE(receiver.pull(out, now));
    EXPECT_TRUE(std::ranges::all_of(out, [](float v) { return v == 0.0F; }));
}

TEST(AudioReceiver, SilenciarDescartaOQueEstavaNaFila) {
    AudioSimulation sim;
    sim.run(1);
    sim.receiver.flush();
    std::vector<float> out(480);
    EXPECT_FALSE(sim.receiver.pull(out, Micros{static_cast<Micros::rep>(sim.now)}));
    EXPECT_TRUE(std::ranges::all_of(out, [](float v) { return v == 0.0F; }));
}
