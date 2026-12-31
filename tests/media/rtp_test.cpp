// Vídeo em RTP: fragmentação, perda, reenvio, ordem e pacotes hostis.
#include <algorithm>
#include <deque>
#include <random>
#include <set>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "md/media/h264.hpp"
#include "md/media/rtp.hpp"

using namespace md;

namespace {

// Gera quadros com conteúdo aleatório, mas sem códigos de início acidentais.
Message makeFrame(std::uint32_t number, std::size_t size, bool keyframe, std::mt19937& random) {
    Message frame;
    frame.stream = StreamId::Screen;
    frame.generation = 0x010203;
    frame.captureUs = 5'000'000 + number * 16'667ULL;
    frame.keyframe = keyframe;
    const auto nal = [&](std::uint8_t header, std::size_t length) {
        Bytes body{header};
        while (body.size() < length) body.push_back(static_cast<std::uint8_t>(random() % 250 + 2));
        h264::appendNal(frame.payload, body);
    };
    if (keyframe) {
        nal(0x67, 20);
        nal(0x68, 6);
    }
    nal(keyframe ? 0x65 : 0x41, size);
    return frame;
}

// Caminho completo entre remetente e receptor, com perda e atraso controlados.
class RtpTest : public testing::Test {
  protected:
    RtpTest()
        : receiver(StreamId::Screen,
                   {.frame = [this](Message&& m) { frames.push_back(std::move(m)); },
                    .nack =
                        [this](std::span<const std::uint16_t> wanted) {
                            nacks += wanted.size();
                            for (const auto s :
                                 rtp::parseFeedback(rtp::buildNack(1, 2, wanted)).nacks) {
                                if (const Bytes* packet = history.find(s)) send(*packet);
                            }
                        },
                    .requestKeyframe = [this] { ++keyframeRequests; }}) {}

    void send(const Bytes& packet) {
        if (std::uniform_real_distribution<>(0, 1)(random) < loss) return;
        inFlight.push_back({now + delay, packet});
    }
    void sendFrame(const Message& frame) {
        for (const Bytes& packet : packetizer.packetizeVideo(frame)) {
            history.store(packet);
            send(packet);
        }
    }
    void advance(Micros duration) {
        for (const Micros end = now + duration; now < end; now += Micros{1'000}) {
            while (!inFlight.empty() && inFlight.front().first <= now) {
                const Bytes packet = std::move(inFlight.front().second);
                inFlight.pop_front();
                receiver.receive(packet, now);
            }
            receiver.tick(now);
        }
    }

    std::mt19937 random{11};
    double loss = 0;
    Micros now{1'000'000};
    Micros delay{2'000};
    std::deque<std::pair<Micros, Bytes>> inFlight;
    rtp::Packetizer packetizer{96, 0xABCD, 90'000};
    rtp::History history;
    std::vector<Message> frames;
    std::size_t nacks = 0;
    int keyframeRequests = 0;
    rtp::VideoReceiver receiver;
};

} // namespace

TEST_F(RtpTest, QuadroGrandeAtravessaIntacto) {
    const Message original = makeFrame(0, 90'000, true, random);
    sendFrame(original);
    advance(Micros{10'000});
    ASSERT_EQ(frames.size(), 1U);
    EXPECT_EQ(frames[0].payload, original.payload);
    EXPECT_EQ(frames[0].generation, original.generation);
    EXPECT_EQ(frames[0].captureUs, original.captureUs);
    EXPECT_TRUE(frames[0].keyframe);
}

TEST_F(RtpTest, PacotesRespeitamOLimiteDaRede) {
    for (const Bytes& packet : packetizer.packetizeVideo(makeFrame(0, 50'000, true, random))) {
        EXPECT_LE(packet.size(), 1220U);
        EXPECT_FALSE(rtp::isRtcp(packet));
    }
}

TEST_F(RtpTest, NaoPedeOutraReferenciaEnquantoUmaChega) {
    // Rede lenta: a referência leva um segundo para atravessar, e um pedido vale 250 ms.
    for (const Bytes& packet : packetizer.packetizeVideo(makeFrame(0, 120'000, true, random))) {
        send(packet);
        advance(Micros{10'000});
    }
    EXPECT_EQ(frames.size(), 1U);
    EXPECT_EQ(keyframeRequests, 0);
}

TEST_F(RtpTest, EsperaDeQuemEnviaNaoPareceFilaDaRede) {
    for (int i = 0; i < 60; ++i) {
        // O remetente segura cada vez mais o quadro; a rede continua igual.
        const Micros held{i * 2'000};
        Message frame = makeFrame(static_cast<std::uint32_t>(i), 5'000, i == 0, random);
        frame.captureUs = static_cast<std::uint64_t>((now - held).count());
        for (Bytes& packet : packetizer.packetizeVideo(frame)) {
            rtp::stampHeld(packet, held);
            send(packet);
        }
        advance(Micros{16'000});
        EXPECT_LT(receiver.counters(now).queueDelay, Micros{2'000});
    }
}

TEST_F(RtpTest, ComFilaNoCaminhoEsperaOReenvioSemRepetirOPedido) {
    std::uint32_t number = 0;
    const auto play = [&](int count, std::size_t size) {
        for (int i = 0; i < count; ++i) {
            Message frame = makeFrame(number, size, number == 0, random);
            ++number;
            frame.captureUs = static_cast<std::uint64_t>(now.count());
            sendFrame(frame);
            advance(Micros{16'000});
        }
    };
    play(30, 5'000);
    // A fila do roteador cresce até 200 ms, e um pacote se perde no meio dela.
    for (int i = 0; i < 10; ++i) {
        delay += Micros{20'000};
        play(1, 5'000);
    }
    play(5, 5'000);
    loss = 1;
    play(1, 1'000);
    loss = 0;
    play(40, 5'000);
    advance(Micros{300'000});
    EXPECT_EQ(frames.size(), number);
    EXPECT_EQ(keyframeRequests, 0);
    EXPECT_LE(nacks, 2U);
}

TEST_F(RtpTest, PerdaDeDoisPorCentoERecuperadaSemPularQuadros) {
    loss = 0.02;
    sendFrame(makeFrame(0, 60'000, true, random));
    for (std::uint32_t i = 1; i <= 300; ++i) {
        sendFrame(makeFrame(i, 20'000, false, random));
        advance(Micros{16'667});
    }
    loss = 0;
    advance(Micros{200'000});
    EXPECT_EQ(frames.size(), 301U);
    EXPECT_GT(nacks, 0U);
    const ReceiveCounters counters = receiver.counters(now);
    const double measured =
        static_cast<double>(counters.lost) / static_cast<double>(counters.expected);
    EXPECT_NEAR(measured, 0.02, 0.01);
}

TEST_F(RtpTest, PerdaIrrecuperavelRecomecaEmQuadroDeReferencia) {
    sendFrame(makeFrame(0, 5'000, true, random));
    advance(Micros{10'000});
    ASSERT_EQ(frames.size(), 1U);
    // Um quadro some por inteiro, inclusive do histórico de retransmissão.
    (void)packetizer.packetizeVideo(makeFrame(1, 5'000, false, random));
    for (std::uint32_t i = 2; i < 15; ++i) {
        sendFrame(makeFrame(i, 5'000, false, random));
        advance(Micros{16'667});
    }
    // Nada que dependa do quadro perdido pode ser mostrado.
    EXPECT_EQ(frames.size(), 1U);
    EXPECT_GE(keyframeRequests, 1);
    sendFrame(makeFrame(15, 5'000, true, random));
    sendFrame(makeFrame(16, 5'000, false, random));
    advance(Micros{20'000});
    ASSERT_EQ(frames.size(), 3U);
    EXPECT_TRUE(frames[1].keyframe);
}

TEST_F(RtpTest, BuracoGrandeDemaisPedeReferenciaNaHora) {
    // O sinal sumiu por quase um segundo e o roteador descartou centenas de pacotes.
    sendFrame(makeFrame(0, 20'000, true, random));
    advance(Micros{10'000});
    const std::size_t gone = packetizer.packetizeVideo(makeFrame(1, 600'000, false, random)).size();
    keyframeRequests = 0;
    sendFrame(makeFrame(2, 20'000, false, random));
    advance(Micros{5'000});
    EXPECT_EQ(keyframeRequests, 1);
    EXPECT_EQ(nacks, 0U); // reenviar tudo custaria bem mais que um quadro novo
    EXPECT_EQ(receiver.counters(now).lost, gone);
    sendFrame(makeFrame(3, 60'000, true, random));
    advance(Micros{5'000});
    ASSERT_EQ(frames.size(), 2U);
    EXPECT_TRUE(frames[1].keyframe);
}

TEST_F(RtpTest, ReenvioMuitoAtrasadoNaoFazOFluxoVoltarNoTempo) {
    sendFrame(makeFrame(0, 20'000, true, random));
    advance(Micros{10'000});
    const std::vector<Bytes> old = packetizer.packetizeVideo(makeFrame(1, 5'000, false, random));
    for (std::uint32_t i = 2; i < 42; ++i) {
        sendFrame(makeFrame(i, 50'000, false, random));
        advance(Micros{16'000});
    }
    // O pedido de reenvio demorou: o pacote velho chega no meio do quadro que resolveria tudo.
    frames.clear();
    const std::vector<Bytes> fresh = packetizer.packetizeVideo(makeFrame(42, 60'000, true, random));
    for (std::size_t i = 0; i < fresh.size(); ++i) {
        if (i == fresh.size() / 2) receiver.receive(old.front(), now);
        receiver.receive(fresh[i], now);
    }
    ASSERT_EQ(frames.size(), 1U);
    EXPECT_TRUE(frames[0].keyframe);
}

TEST_F(RtpTest, ForaDeOrdemNaoContaComoPerda) {
    auto packets = packetizer.packetizeVideo(makeFrame(0, 20'000, true, random));
    ASSERT_GT(packets.size(), 6U);
    std::swap(packets[3], packets[5]);
    for (const Bytes& packet : packets) receiver.receive(packet, now);
    EXPECT_EQ(frames.size(), 1U);
    EXPECT_EQ(nacks, 0U);
    EXPECT_EQ(receiver.counters(now).lost, 0U);
}

TEST_F(RtpTest, SuportaAVoltaDoContadorDeSequencia) {
    // 90 mil pacotes dão mais de uma volta em 16 bits.
    sendFrame(makeFrame(0, 1'000, true, random));
    Message frame = makeFrame(1, 23'000, false, random);
    for (std::uint32_t i = 1; i <= 4'500; ++i) {
        frame.captureUs += 16'667;
        sendFrame(frame);
        while (!inFlight.empty()) {
            receiver.receive(inFlight.front().second, now);
            inFlight.pop_front();
        }
        now += Micros{16'667};
    }
    EXPECT_EQ(frames.size(), 4'501U);
}

TEST_F(RtpTest, ComecarNoMeioDeUmQuadroPedeReferencia) {
    const auto packets = packetizer.packetizeVideo(makeFrame(0, 20'000, true, random));
    for (std::size_t i = 4; i < packets.size(); ++i) receiver.receive(packets[i], now);
    EXPECT_TRUE(frames.empty());
    EXPECT_GE(keyframeRequests, 1);
}

TEST(RtpFormat, RejeitaPacotesMalformados) {
    Message frame;
    frame.payload = Bytes{1, 2, 3};
    rtp::Packetizer packetizer(111, 1, 48'000);
    const Bytes valid = packetizer.packetizeAudio(frame);
    EXPECT_TRUE(rtp::parse(valid));
    EXPECT_FALSE(rtp::parse(BytesView(valid).first(10)));
    Bytes version = valid;
    version[0] = 0x10;
    EXPECT_FALSE(rtp::parse(version));
    Bytes extension = valid;
    extension[14] = 0xFF; // extensão maior que o pacote
    EXPECT_FALSE(rtp::parse(extension));
    Bytes padding = valid;
    padding[0] |= 0x20;
    padding.push_back(200); // enchimento maior que o pacote
    EXPECT_FALSE(rtp::parse(padding));
}

TEST(RtpFormat, BytesAleatoriosNuncaQuebramOReceptor) {
    std::mt19937 random(3);
    rtp::VideoReceiver receiver(StreamId::Camera, {.frame = [](Message&&) {},
                                                   .nack = [](std::span<const std::uint16_t>) {},
                                                   .requestKeyframe = [] {}});
    Micros now{0};
    for (int i = 0; i < 20'000; ++i) {
        Bytes noise(random() % 64);
        std::ranges::generate(noise, [&] { return static_cast<std::uint8_t>(random()); });
        if (noise.size() > 2) noise[0] = 0x90;
        receiver.receive(noise, now += Micros{100});
        (void)rtp::parseFeedback(noise);
    }
}

TEST(RtpFeedback, NackCodificaListasEsparsas) {
    const std::vector<std::uint16_t> wanted{10, 11, 26, 27, 500, 65535};
    const auto parsed = rtp::parseFeedback(rtp::buildNack(1, 2, wanted)).nacks;
    EXPECT_EQ(std::set(parsed.begin(), parsed.end()), std::set(wanted.begin(), wanted.end()));
    EXPECT_TRUE(rtp::parseFeedback(rtp::buildPli(1, 2)).keyframe);
    EXPECT_TRUE(rtp::isRtcp(rtp::buildPli(1, 2)));
}

TEST(RtpFeedback, AnotacaoVaiEVoltaInteira) {
    for (const std::string text : {"{}", "abc", "0123", R"({"type":"ping","t":1})"}) {
        const Bytes message(text.begin(), text.end());
        const Bytes packet = rtp::buildNote(7, message);
        EXPECT_TRUE(rtp::isRtcp(packet));
        EXPECT_EQ(packet.size() % 4, 0U);
        const rtp::Feedback feedback = rtp::parseFeedback(packet);
        EXPECT_FALSE(feedback.keyframe);
        EXPECT_TRUE(feedback.nacks.empty());
        // Só podem sobrar os espaços que completam a última palavra.
        std::string read(feedback.note.begin(), feedback.note.end());
        read.erase(read.find_last_not_of(' ') + 1);
        EXPECT_EQ(read, text);
    }
}

TEST(RtpFeedback, AnotacaoCortadaOuDeOutroProgramaEIgnorada) {
    const Bytes message{'{', '"', 'a', '"', ':', '1', '}'};
    const Bytes packet = rtp::buildNote(7, message);
    for (std::size_t size = 0; size < packet.size(); ++size) {
        EXPECT_TRUE(rtp::parseFeedback(BytesView(packet).first(size)).note.empty());
    }
    Bytes other = packet;
    other[8] = 'X';
    EXPECT_TRUE(rtp::parseFeedback(other).note.empty());
}
