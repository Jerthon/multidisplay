// O ciclo inteiro da adaptação à rede em tempo simulado: quem envia, um roteador com fila, quem
// recebe e o controle de qualidade, todos de verdade. Só a rede e o codificador são simulados.
#include <algorithm>
#include <cstdint>
#include <deque>
#include <functional>
#include <optional>
#include <random>
#include <tuple>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include "md/core/quality.hpp"
#include "md/media/h264.hpp"
#include "md/media/rtp.hpp"
#include "md/transport/video_pacer.hpp"

using namespace md;

namespace {

constexpr Micros kStep{1'000};
constexpr Micros kReportInterval{50'000};
constexpr Micros kPropagation{3'000};
constexpr Micros kEncoding{12'000};
constexpr double kRouterQueue = 400e3; // bytes; em 8 Mb/s, 400 ms
constexpr std::size_t kOverhead = 66;  // cabeçalhos de IP, UDP e quadro
constexpr Micros kMaxBacklog{33'000};  // o mesmo limite do motor do computador

class AdaptationTest : public testing::Test {
  protected:
    AdaptationTest()
        : receiver(StreamId::Screen,
                   {.frame = [this](Message&& frame) { arrived(frame); },
                    .nack =
                        [this](std::span<const std::uint16_t> wanted) {
                            back([this, list = std::vector(wanted.begin(), wanted.end())] {
                                pacer.resend(list);
                            });
                        },
                    .requestKeyframe =
                        [this] {
                            ++keyframeRequests;
                            back([this] { keyframeWanted = true; });
                        }}) {
        apply();
    }

    void run(Micros duration) {
        for (const Micros end = now + duration; now < end; now += kStep) {
            if (now >= upBlocked) deliverDue(returning);
            if (now >= frozenUntil) capture();
            while (!encoding.empty() && encoding.front().first <= now) {
                sentBytes += encoding.front().second.payload.size();
                pacer.enqueue(std::move(encoding.front().second), now);
                encoding.pop_front();
            }
            while (auto packet = pacer.next(now)) transmit(std::move(*packet));
            carry();
            while (!road.empty() && road.front().first <= now) {
                receiver.receive(road.front().second, now);
                road.pop_front();
            }
            receiver.tick(now);
            if (now >= nextReport && now >= receiverFrozen) report();
        }
    }
    // Esquece o que foi medido até aqui.
    void forget() {
        delays.clear();
        longestGap = Micros{0};
        lowestBitrate = controller.target().bitrate;
        keyframeRequests = 0;
    }
    [[nodiscard]] Micros delay95() {
        std::ranges::sort(delays);
        return delays.empty() ? Micros::max() : delays[delays.size() * 95 / 100];
    }

    double linkBps = 50e6;
    double loss = 0.0;
    // Bytes por quadro em Full HD que o codificador não consegue reduzir, por mais que se peça.
    double stubborn = 0.0;
    // Bytes de cada quadro de um conteúdo leve, que nem chega perto da taxa pedida.
    std::optional<double> light;
    double page = 0.0;        // bytes do próximo quadro, quando a tela muda inteira
    Micros upBlocked{0};      // até aqui, nada volta de quem recebe
    Micros receiverFrozen{0}; // até aqui, quem recebe não relata nada
    Micros frozenUntil{0};    // até aqui, quem envia não produz nenhum quadro

    Micros now{1'000'000'000};
    VideoQualityController controller{
        {1920, 1080}, 20'000'000, screenLevels(QualityProfile::Automatic)};
    std::vector<Micros> delays;
    Micros longestGap{0};
    std::uint32_t lowestBitrate = 20'000'000;
    int keyframeRequests = 0;

  private:
    template <class F> void back(F action) {
        returning.emplace_back(now + kPropagation, std::move(action));
    }
    void deliverDue(std::deque<std::pair<Micros, std::function<void()>>>& queue) {
        while (!queue.empty() && queue.front().first <= now) {
            const auto action = std::move(queue.front().second);
            queue.pop_front();
            action();
        }
    }
    void capture() {
        const VideoTarget& target = controller.target();
        const Micros interval{1'000'000 / target.fps};
        if (!limiter.ready(now, interval) || pacer.backlog(now) > kMaxBacklog) return;
        limiter.take(now, interval);
        const double pixels =
            static_cast<double>(target.video.width) * target.video.height / (1920.0 * 1080.0);
        Message frame;
        frame.stream = StreamId::Screen;
        frame.captureUs = static_cast<std::uint64_t>(now.count());
        frame.keyframe = std::exchange(keyframeWanted, false);
        const double wanted = target.bitrate / 8.0 / target.fps;
        const double size =
            std::max({page, stubborn * pixels, std::min(light.value_or(wanted), wanted)});
        page = 0.0;
        Bytes nal(static_cast<std::size_t>(size), 0x55);
        if (frame.keyframe) {
            h264::appendNal(frame.payload, Bytes{0x67, 0x55, 0x55});
            h264::appendNal(frame.payload, Bytes{0x68, 0x55, 0x55});
            nal.resize(nal.size() * 3 / 2, 0x55);
        }
        nal[0] = frame.keyframe ? 0x65 : 0x41;
        h264::appendNal(frame.payload, nal);
        encoding.emplace_back(now + kEncoding, std::move(frame));
    }
    void transmit(Bytes&& packet) {
        if (queuedBytes > kRouterQueue) return;
        queuedBytes += static_cast<double>(packet.size());
        router.push_back(std::move(packet));
    }
    // O roteador escoa a fila na velocidade que o enlace tem agora.
    void carry() {
        const double perStep = linkBps / 8e6 * static_cast<double>(kStep.count());
        credit = router.empty() ? 0.0 : credit + perStep;
        while (!router.empty() && credit > 0) {
            Bytes packet = std::move(router.front());
            router.pop_front();
            queuedBytes -= static_cast<double>(packet.size());
            credit -= static_cast<double>(packet.size() + kOverhead);
            if (std::uniform_real_distribution<>(0, 1)(random) < loss) continue;
            road.emplace_back(now + kPropagation, std::move(packet));
        }
    }
    void arrived(const Message& frame) {
        delays.push_back(now - Micros{static_cast<Micros::rep>(frame.captureUs)});
        if (lastFrame > Micros{0}) longestGap = std::max(longestGap, now - lastFrame);
        lastFrame = now;
    }
    void report() {
        nextReport = now + kReportInterval;
        const ReceiveCounters total = receiver.counters(now);
        msg::ReceiverReport sent;
        sent.at = static_cast<std::uint64_t>(now.count());
        sent.expected = total.expected;
        sent.lost = total.lost;
        sent.bytes = total.bytes;
        sent.queueDelayUs = static_cast<std::uint32_t>(total.queueDelay.count());
        back([this, sent] {
            const auto sample = meter.add(sent, sentBytes, pacer.takeStats(now));
            if (sample) controller.update(now, *sample);
            apply();
        });
    }
    void apply() {
        pacer.setTargetBitrate(controller.target().bitrate);
        pacer.setLinkLimit(controller.limit());
        lowestBitrate = std::min(lowestBitrate, controller.target().bitrate);
    }

    std::mt19937 random{5};
    FrameLimiter limiter;
    VideoPacer pacer{rtp::Packetizer(96, 1, 90'000)};
    rtp::VideoReceiver receiver;
    LinkMeter meter;
    std::deque<std::pair<Micros, Message>> encoding;
    std::deque<std::pair<Micros, Bytes>> road;
    std::deque<std::pair<Micros, std::function<void()>>> returning;
    std::deque<Bytes> router;
    double queuedBytes = 0.0;
    double credit = 0.0;
    Micros lastFrame{0};
    Micros nextReport{0};
    std::uint64_t sentBytes = 0;
    bool keyframeWanted = true;
};

} // namespace

TEST_F(AdaptationTest, NaRedeDeReferenciaNadaMuda) {
    run(Micros{20'000'000});
    EXPECT_EQ(controller.target().level, 0);
    EXPECT_EQ(controller.limit().bps, 0U);
    EXPECT_LT(delay95(), Micros{40'000});
    EXPECT_LT(longestGap, Micros{60'000});
}

TEST_F(AdaptationTest, QuedaParaOitoMegabitsNaoCongelaAImagem) {
    // T08 com o pior conteúdo: um chuvisco que o codificador não consegue reduzir.
    stubborn = 48'000;
    run(Micros{10'000'000});
    forget();
    linkBps = 8e6;
    loss = 0.02;
    run(Micros{10'000'000});
    EXPECT_LT(longestGap, Micros{500'000});
    forget();
    run(Micros{40'000'000});
    EXPECT_LE(delay95(), Micros{120'000});
    EXPECT_LT(longestGap, Micros{250'000});
    EXPECT_EQ(controller.target().fps, 30);
    // O que a imagem espera em quem envia não pode parecer fila da rede: a taxa desceria em
    // espiral.
    EXPECT_GE(lowestBitrate, 3'000'000U);

    linkBps = 50e6;
    loss = 0.001;
    run(Micros{60'000'000});
    EXPECT_EQ(controller.target().level, 0);
}

TEST_F(AdaptationTest, SemPerdaAQuedaNaoCustaNenhumQuadroInteiro) {
    run(Micros{10'000'000});
    forget();
    linkBps = 8e6;
    run(Micros{20'000'000});
    EXPECT_EQ(keyframeRequests, 0);
    EXPECT_LT(longestGap, Micros{500'000});
}

TEST_F(AdaptationTest, SemPerdaConteudoQueNaoComprimeTambemReduzAImagem) {
    // A rede fica limpa porque o excesso espera aqui, e é essa fila que precisa pedir a redução.
    stubborn = 48'000;
    run(Micros{10'000'000});
    linkBps = 8e6;
    run(Micros{20'000'000});
    forget();
    run(Micros{40'000'000});
    EXPECT_LE(delay95(), Micros{120'000});
    EXPECT_GE(static_cast<double>(delays.size()) / 40.0, 28.0);
}

TEST_F(AdaptationTest, SolucoDoSinalNaoDerrubaAQualidade) {
    run(Micros{10'000'000});
    for (int i = 0; i < 6; ++i) {
        // Interferência de 150 ms, comum em uma rede sem fio.
        linkBps = 1e6;
        run(Micros{150'000});
        linkBps = 50e6;
        run(Micros{4'850'000});
    }
    EXPECT_EQ(controller.target().level, 0);
    EXPECT_GT(controller.target().bitrate, 10'000'000U);
}

TEST_F(AdaptationTest, PcQueParouPorUmInstanteNaoEConfundidoComRedeLenta) {
    // Sem memória livre, por exemplo, o computador inteiro para com alguns pacotes no caminho. O
    // pouco que passa nessa hora não mede a rede.
    run(Micros{10'000'000});
    for (int i = 0; i < 6; ++i) {
        linkBps = 0.1e6;
        frozenUntil = now + Millis{700};
        run(Millis{700});
        linkBps = 50e6;
        run(Millis{50});
        forget();
        run(Micros{4'000'000});
        EXPECT_LT(longestGap, Micros{100'000});
        EXPECT_GT(lowestBitrate, 10'000'000U);
    }
    EXPECT_EQ(controller.target().level, 0);
}

TEST_F(AdaptationTest, ConteudoMedioEmRedeJustaNaoAcumulaAtraso) {
    // Dez quilobytes por quadro quase cabem em 5 Mb/s. A fila cresce devagar, e cortar só a folga
    // da taxa pedida não a desfaria.
    light = 10e3;
    run(Micros{3'000'000});
    linkBps = 5e6;
    loss = 0.02;
    run(Micros{3'000'000});
    forget();
    run(Micros{17'000'000});
    EXPECT_LE(delay95(), Micros{120'000});
}

TEST_F(AdaptationTest, RedeQueOscilaFicaComATaxaDoPiorMomento) {
    // Longe do roteador, a banda vai e volta. Voltar à taxa cheia a cada melhora encheria a fila de
    // novo na piora seguinte.
    const auto swing = [this](int times) {
        for (int i = 0; i < times; ++i) {
            linkBps = 10e6;
            run(Micros{1'000'000});
            linkBps = 50e6;
            run(Micros{1'000'000});
        }
    };
    run(Micros{3'000'000});
    swing(4);
    forget();
    swing(10);
    EXPECT_LE(delay95(), Micros{120'000});
    EXPECT_LT(longestGap, Micros{100'000});
}

TEST_F(AdaptationTest, PausasEmCachoNaoEstrangulamOEnvioDepois) {
    // Medidas em um computador que ficou sem memória livre: cinco pausas em dois segundos.
    run(Micros{10'000'000});
    for (const int length : {89, 206, 90, 512, 502}) {
        const Micros until = now + Millis{length};
        linkBps = 0.05e6;
        upBlocked = frozenUntil = receiverFrozen = until;
        run(Millis{length});
        linkBps = 50e6;
        run(Millis{120});
    }
    forget();
    page = 300e3;
    run(Micros{3'000'000});
    EXPECT_LT(*std::ranges::max_element(delays), Micros{200'000});
    EXPECT_LT(longestGap, Micros{200'000});
    EXPECT_GT(controller.target().bitrate, 10'000'000U);
}

TEST_F(AdaptationTest, SolucoComATelaParadaNaoAtrasaAProximaPagina) {
    light = 400;
    run(Micros{10'000'000});
    linkBps = 0.05e6;
    run(Millis{200});
    linkBps = 50e6;
    run(Millis{300});
    forget();
    page = 400e3; // uma página inteira de texto, em um só quadro
    run(Micros{4'000'000});
    EXPECT_GT(delays.size(), 200U);
    EXPECT_LT(*std::ranges::max_element(delays), Micros{150'000});
}

namespace {

// Um soluço do sinal: por quanto tempo, em que ponto entre dois relatórios, e se quem recebe também
// parou.
class HiccupTest : public AdaptationTest,
                   public testing::WithParamInterface<std::tuple<int, int, bool, bool>> {};

} // namespace

TEST_P(HiccupTest, SoCustaOTempoQueDurou) {
    const auto [length, phase, frozen, still] = GetParam();
    if (still) light = 400;
    run(Micros{3'000'000} + Millis{phase});
    linkBps = 0.05e6; // só um pacote ou outro ainda passa
    upBlocked = now + Millis{length};
    if (frozen) receiverFrozen = upBlocked - Millis{phase % 30};
    run(Millis{length});
    linkBps = 50e6;
    run(Millis{60});
    forget();
    run(Millis{240});
    const Micros pause = longestGap;
    forget();
    page = 300e3; // a tela muda inteira logo depois
    run(Micros{3'000'000});
    EXPECT_LT(std::max(pause, longestGap), Micros{200'000});
    EXPECT_LT(*std::ranges::max_element(delays), Micros{200'000});
    EXPECT_GT(controller.target().bitrate, 15'000'000U);
}

INSTANTIATE_TEST_SUITE_P(Solucos, HiccupTest,
                         testing::Combine(testing::Values(250, 400, 700), testing::Values(0, 35),
                                          testing::Bool(), testing::Bool()));
