// Espaçamento dos pacotes de vídeo e descarte de quadros velhos.
#include <numeric>

#include <gtest/gtest.h>

#include "md/media/h264.hpp"
#include "md/transport/video_pacer.hpp"

using namespace md;

namespace {

Message frame(std::size_t size, bool keyframe) {
    Message message;
    message.stream = StreamId::Screen;
    message.keyframe = keyframe;
    Bytes nal(size, 0x55);
    nal[0] = keyframe ? 0x65 : 0x41;
    h264::appendNal(message.payload, nal);
    return message;
}

class PacerTest : public testing::Test {
  protected:
    // Envia tudo o que for liberado durante o período e devolve quantos pacotes saíram.
    std::size_t run(Micros duration) {
        std::size_t count = 0;
        for (const Micros end = now + duration; now < end; now += Micros{100}) {
            while (auto packet = pacer.next(now)) {
                bytes += packet->size();
                sequences.push_back(rtp::parse(*packet)->sequence);
                ++count;
            }
        }
        return count;
    }
    VideoPacer pacer{rtp::Packetizer(96, 1, 90'000)};
    Micros now{1'000'000};
    std::size_t bytes = 0;
    std::vector<std::uint16_t> sequences;
};

} // namespace

TEST_F(PacerTest, EspalhaUmQuadroGrandeNoTempo) {
    pacer.setTargetBitrate(20'000'000); // 60 Mbps com a folga
    pacer.enqueue(frame(300'000, true), now);
    run(Micros{20'000});
    // 60 Mbps em 20 ms são 150 KB, mais a rajada inicial.
    EXPECT_NEAR(static_cast<double>(bytes), 162'500, 6'000);
    run(Micros{30'000});
    EXPECT_GT(bytes, 300'000U);
    EXPECT_FALSE(pacer.waitTime(now));
}

TEST_F(PacerTest, CapacidadeConhecidaSeguraOExcessoAntesDaRede) {
    pacer.setTargetBitrate(20'000'000);
    pacer.setLinkLimit({.bps = 8'000'000});
    pacer.enqueue(frame(200'000, true), now);
    run(Micros{100'000});
    // 8 Mb/s em 100 ms são 100 KB, mais a rajada inicial. O resto continua aqui, e aparece.
    EXPECT_NEAR(static_cast<double>(bytes), 112'500, 6'000);
    EXPECT_GE(pacer.backlog(now), Micros{99'000});
    pacer.setLinkLimit({});
    run(Micros{20'000});
    EXPECT_GT(bytes, 200'000U);
}

TEST_F(PacerTest, EsperaARedeEsvaziarSemDescartarNada) {
    pacer.enqueue(frame(20'000, true), now);
    run(Micros{50'000});
    pacer.enqueue(frame(20'000, false), now);
    pacer.setLinkLimit({.bps = 8'000'000, .drainedAt = now + Micros{400'000}});
    sequences.clear();
    // Para a captura, o que importa é quanto falta para poder sair.
    EXPECT_EQ(pacer.backlog(now), Micros{400'000});
    EXPECT_EQ(run(Micros{300'000}), 0U);
    EXPECT_NEAR(static_cast<double>(pacer.waitTime(now)->count()), 100'000, 200);
    // Um reenvio não espera: quem recebe está parado por ele.
    const std::vector<std::uint16_t> wanted{3};
    pacer.resend(wanted);
    EXPECT_EQ(run(Micros{10'000}), 1U);
    EXPECT_EQ(pacer.enqueue(frame(20'000, false), now), VideoPacer::Result::Queued);
    EXPECT_GT(run(Micros{150'000}), 30U);
    EXPECT_FALSE(pacer.waitTime(now));
}

TEST_F(PacerTest, CadaPacoteDizQuantoEsperou) {
    // Quem recebe precisa separar esta espera da fila da rede.
    Message slow = frame(100'000, true);
    slow.captureUs = static_cast<std::uint64_t>((now - Micros{10'000}).count());
    pacer.setLinkLimit({.bps = 8'000'000});
    pacer.enqueue(std::move(slow), now);
    EXPECT_NEAR(static_cast<double>(rtp::parse(*pacer.next(now))->held.count()), 10'000, 100);
    run(Micros{50'000});
    now += Micros{2'000};
    EXPECT_NEAR(static_cast<double>(rtp::parse(*pacer.next(now))->held.count()), 62'000, 1'500);
}

TEST_F(PacerTest, QuadroPequenoSaiNaHora) {
    pacer.enqueue(frame(8'000, true), now);
    EXPECT_EQ(run(Micros{100}), 7U);
}

TEST_F(PacerTest, FilaVelhaDescartaQuadrosInteirosSemLacunaNaNumeracao) {
    pacer.enqueue(frame(2'000'000, true), now);
    run(Micros{10'000});
    pacer.enqueue(frame(5'000, false), now);
    now += Micros{300'000};
    // O relógio saltou, então a fila está velha e o próximo quadro pede referência.
    EXPECT_EQ(pacer.enqueue(frame(5'000, false), now), VideoPacer::Result::NeedKeyframe);
    EXPECT_EQ(pacer.enqueue(frame(5'000, false), now), VideoPacer::Result::Dropped);
    EXPECT_EQ(pacer.enqueue(frame(5'000, true), now), VideoPacer::Result::Queued);
    run(Micros{1'000'000});
    for (std::size_t i = 1; i < sequences.size(); ++i) {
        ASSERT_EQ(static_cast<std::uint16_t>(sequences[i - 1] + 1), sequences[i]);
    }
}

TEST_F(PacerTest, RetransmissaoPassaNaFrenteESemDuplicar) {
    pacer.enqueue(frame(20'000, true), now);
    run(Micros{50'000});
    pacer.enqueue(frame(20'000, false), now);
    const std::vector<std::uint16_t> wanted{3, 5, 3, 60'000};
    pacer.resend(wanted);
    sequences.clear();
    run(Micros{50'000});
    ASSERT_GT(sequences.size(), 3U);
    EXPECT_EQ(sequences[0], 3);
    EXPECT_EQ(sequences[1], 5);
    EXPECT_GT(sequences[2], 5);
}

TEST_F(PacerTest, ReenviosNaoTomamARedeCheia) {
    pacer.setTargetBitrate(4'000'000);
    pacer.enqueue(frame(400'000, true), now);
    run(Micros{200'000});
    // O outro lado pede tudo de novo a cada 20 ms, como faz quando a rede não dá conta.
    std::vector<std::uint16_t> everything(300);
    std::iota(everything.begin(), everything.end(), std::uint16_t{0});
    bytes = 0;
    for (int i = 0; i < 100; ++i) {
        pacer.resend(everything);
        run(Micros{20'000});
    }
    // Em dois segundos: 30% da taxa mais a reserva inicial.
    EXPECT_LT(bytes, 370'000U);
    EXPECT_GT(bytes, 300'000U);
}
