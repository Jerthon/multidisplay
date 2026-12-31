// Multiplexação no cabo: prioridade entre fluxos, prazos e cabeçalhos hostis.
#include <algorithm>
#include <random>
#include <vector>

#include <gtest/gtest.h>

#include "md/core/mux.hpp"

using namespace md;

namespace {

Message make(StreamId stream, std::size_t size, bool keyframe = false, std::uint8_t fill = 7) {
    Message message;
    message.stream = stream;
    message.generation = 3;
    message.captureUs = 123456789;
    message.keyframe = keyframe;
    message.payload.assign(size, fill);
    return message;
}

class MuxTest : public testing::Test {
  protected:
    // Escoa a fila inteira e devolve os bytes que sairiam pelo cabo.
    Bytes drain() {
        Bytes wire;
        while (scheduler.next(wire)) {
        }
        return wire;
    }

    std::vector<Message> decode(BytesView wire, std::size_t chunk = SIZE_MAX) {
        std::vector<Message> messages;
        while (!wire.empty()) {
            const std::size_t take = std::min(chunk, wire.size());
            EXPECT_TRUE(decoder.feed(wire.first(take),
                                     [&](Message&& m) { messages.push_back(std::move(m)); }));
            wire = wire.subspan(take);
        }
        return messages;
    }

    ManualClock clock;
    SendScheduler scheduler{clock};
    FrameDecoder decoder;
};

} // namespace

TEST_F(MuxTest, RemontaMensagensComQualquerCorteDoCanal) {
    std::mt19937 random(42);
    for (const std::size_t chunk :
         {std::size_t{1}, std::size_t{13}, std::size_t{512}, std::size_t{16384}, SIZE_MAX}) {
        Message video = make(StreamId::Screen, 100'000, true);
        std::ranges::generate(video.payload, [&] { return static_cast<std::uint8_t>(random()); });
        const Bytes expected = video.payload;
        ASSERT_EQ(scheduler.enqueue(std::move(video)), SendScheduler::Result::Queued);
        scheduler.enqueue(make(StreamId::Control, 10));
        const auto messages = decode(drain(), chunk);
        ASSERT_EQ(messages.size(), 2U);
        EXPECT_EQ(messages[0].stream, StreamId::Control);
        EXPECT_EQ(messages[1].payload, expected);
        EXPECT_EQ(messages[1].generation, 3U);
        EXPECT_EQ(messages[1].captureUs, 123456789U);
        EXPECT_TRUE(messages[1].keyframe);
    }
}

TEST_F(MuxTest, ToqueInterrompeUmQuadroDeVideoEmAndamento) {
    scheduler.enqueue(make(StreamId::Screen, 200'000, true));
    Bytes wire;
    ASSERT_TRUE(scheduler.next(wire));
    // Chega um toque com o quadro pela metade: ele precisa sair no fragmento seguinte.
    scheduler.enqueue(make(StreamId::Touch, 26));
    const std::size_t before = wire.size();
    ASSERT_TRUE(scheduler.next(wire));
    EXPECT_EQ(wire.size() - before, mux::kHeaderSize + 26);
    const Bytes rest = drain();
    wire.insert(wire.end(), rest.begin(), rest.end());
    const auto messages = decode(wire);
    ASSERT_EQ(messages.size(), 2U);
    EXPECT_EQ(messages[0].stream, StreamId::Touch);
    EXPECT_EQ(messages[1].payload.size(), 200'000U);
}

TEST_F(MuxTest, FragmentosCabemEmUmRegistroTls) {
    scheduler.enqueue(make(StreamId::Camera, 1'000'000, true));
    for (Bytes wire; scheduler.next(wire); wire.clear()) EXPECT_LE(wire.size(), 16384U);
}

TEST_F(MuxTest, AudioVencidoNaoOcupaOCabo) {
    scheduler.enqueue(make(StreamId::Playback, 100, false, 1));
    clock.advance(Micros{200'000});
    scheduler.enqueue(make(StreamId::Playback, 100, false, 2));
    const auto messages = decode(drain());
    ASSERT_EQ(messages.size(), 1U);
    EXPECT_EQ(messages[0].payload[0], 2);
    // A lacuna na sequência avisa o receptor de que houve perda.
    EXPECT_EQ(messages[0].sequence, 1U);
}

TEST_F(MuxTest, VideoParadoPedeQuadroDeReferencia) {
    scheduler.enqueue(make(StreamId::Screen, 100, true));
    clock.advance(Micros{300'000});
    EXPECT_EQ(scheduler.enqueue(make(StreamId::Screen, 100)), SendScheduler::Result::NeedKeyframe);
    // Quadros que dependem do que foi descartado não adiantam nada.
    EXPECT_EQ(scheduler.enqueue(make(StreamId::Screen, 100)), SendScheduler::Result::Dropped);
    EXPECT_EQ(scheduler.enqueue(make(StreamId::Screen, 100, true)), SendScheduler::Result::Queued);
    const auto messages = decode(drain());
    ASSERT_EQ(messages.size(), 1U);
    EXPECT_TRUE(messages[0].keyframe);
}

TEST_F(MuxTest, DescartarAbortaQuadroParcialmenteEnviado) {
    scheduler.enqueue(make(StreamId::Camera, 100'000, true));
    Bytes wire;
    ASSERT_TRUE(scheduler.next(wire));
    scheduler.discard(StreamId::Camera);
    const Bytes rest = drain();
    wire.insert(wire.end(), rest.begin(), rest.end());
    EXPECT_LT(wire.size(), 20'000U);
    EXPECT_TRUE(decode(wire).empty());
    // Depois de religar, só um quadro de referência é aceito.
    EXPECT_EQ(scheduler.enqueue(make(StreamId::Camera, 10)), SendScheduler::Result::Dropped);
    scheduler.enqueue(make(StreamId::Camera, 10, true));
    EXPECT_EQ(decode(drain()).size(), 1U);
}

TEST_F(MuxTest, MovimentosDeToqueCedemSobPressaoMasOFimNao) {
    SendScheduler::Result last = SendScheduler::Result::Queued;
    for (int i = 0; i < 100; ++i) last = scheduler.enqueue(make(StreamId::Touch, 26), true);
    EXPECT_EQ(last, SendScheduler::Result::Dropped);
    EXPECT_EQ(scheduler.enqueue(make(StreamId::Touch, 26), false), SendScheduler::Result::Queued);
}

TEST_F(MuxTest, ControleCheioAcusaEnlaceParado) {
    SendScheduler::Result last = SendScheduler::Result::Queued;
    for (int i = 0; i < 300; ++i) last = scheduler.enqueue(make(StreamId::Control, 10));
    EXPECT_EQ(last, SendScheduler::Result::Overflow);
}

TEST_F(MuxTest, RejeitaCabecalhosHostis) {
    const auto rejects = [](std::size_t offset, std::uint8_t value) {
        ManualClock ownClock;
        SendScheduler sender(ownClock);
        sender.enqueue(make(StreamId::Control, 10));
        Bytes wire;
        EXPECT_TRUE(sender.next(wire));
        wire[offset] = value;
        FrameDecoder receiver;
        return !receiver.feed(wire, [](Message&&) {});
    };
    EXPECT_TRUE(rejects(0, 9));     // versão desconhecida
    EXPECT_TRUE(rejects(1, 77));    // fluxo inexistente
    EXPECT_TRUE(rejects(2, 0x80));  // indicador desconhecido
    EXPECT_TRUE(rejects(2, 0));     // continuação sem início
    EXPECT_TRUE(rejects(3, 1));     // campo reservado
    EXPECT_TRUE(rejects(20, 0xFF)); // fragmento maior que o permitido
    EXPECT_TRUE(rejects(24, 0xFF)); // mensagem maior que o teto do fluxo
}

TEST_F(MuxTest, BytesAleatoriosNuncaQuebramODecodificador) {
    std::mt19937 random(7);
    for (int round = 0; round < 2000; ++round) {
        Bytes noise(random() % 200);
        std::ranges::generate(noise, [&] { return static_cast<std::uint8_t>(random() % 8); });
        FrameDecoder fresh;
        (void)fresh.feed(noise, [](Message&&) {});
    }
}

TEST(FrameDecoder, MensagemRepetidaEViolacao) {
    ManualClock clock;
    SendScheduler scheduler(clock);
    Message message;
    message.stream = StreamId::Control;
    message.payload = {1, 2, 3};
    scheduler.enqueue(std::move(message));
    Bytes wire;
    ASSERT_TRUE(scheduler.next(wire));
    FrameDecoder decoder;
    int count = 0;
    const auto handler = [&](Message&&) { ++count; };
    EXPECT_TRUE(decoder.feed(wire, handler));
    EXPECT_FALSE(decoder.feed(wire, handler));
    EXPECT_EQ(count, 1);
}

TEST(SendScheduler, AcrescentaAoBufferSemApagarOQueJaEstavaNele) {
    ManualClock clock;
    SendScheduler scheduler(clock);
    for (int i = 0; i < 3; ++i) {
        Message message;
        message.stream = StreamId::Control;
        message.payload = {static_cast<std::uint8_t>(i)};
        scheduler.enqueue(std::move(message));
    }
    Bytes wire;
    while (scheduler.next(wire)) {
    }
    FrameDecoder decoder;
    std::vector<std::uint8_t> received;
    EXPECT_TRUE(decoder.feed(wire, [&](Message&& m) { received.push_back(m.payload[0]); }));
    EXPECT_EQ(received, (std::vector<std::uint8_t>{0, 1, 2}));
}
