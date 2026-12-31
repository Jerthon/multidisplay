// Adaptação de vídeo com uma rede simulada: quando reduzir, quando voltar e o ritmo dos quadros.
#include <gtest/gtest.h>

#include "md/core/quality.hpp"

using namespace md;

namespace {

constexpr Micros kStep{100'000};

class QualityTest : public testing::Test {
  protected:
    // Enlace com capacidade fixa: o excesso vira fila, como em um roteador de verdade.
    void runLink(Micros duration, double capacityBps, double loss = 0.0) {
        const double seconds = 0.1;
        for (Micros t{0}; t < duration; t += kStep) {
            now += kStep;
            double sent = std::max<double>(controller.target().bitrate, stubborn);
            const LinkLimit limit = controller.limit();
            if (limit.bps > 0) sent = std::min<double>(sent, limit.bps);
            if (now <= limit.drainedAt) sent = 0.0;
            const double carried = std::min(queueBits + sent * seconds, capacityBps * seconds);
            queueBits += sent * seconds - carried;
            LinkSample sample;
            sample.lossRatio = loss;
            sample.queueDelay = Micros{static_cast<Micros::rep>(queueBits / capacityBps * 1e6)};
            sample.receivedBps = carried / seconds;
            sample.sentBps = sent;
            sample.inFlight = queueBits / 8;
            worstQueue = std::max(worstQueue, sample.queueDelay);
            feed(sample);
        }
    }
    void run(Micros duration, const LinkSample& sample) {
        for (Micros t{0}; t < duration; t += kStep) {
            now += kStep;
            feed(sample);
        }
    }
    void feed(const LinkSample& sample) {
        const VideoTarget before = controller.target();
        controller.update(now, sample);
        levelChanges += controller.target().level != before.level ? 1 : 0;
        noticeChanges += controller.target().cause != before.cause ? 1 : 0;
    }

    Micros now{1'000'000'000};
    double queueBits = 0;
    double stubborn = 0; // o mínimo que o codificador consegue produzir com o conteúdo atual
    Micros worstQueue{0};
    int levelChanges = 0;
    int noticeChanges = 0; // vezes em que o motivo mostrado à pessoa mudou
    VideoQualityController controller{
        {1920, 1080}, 20'000'000, screenLevels(QualityProfile::Automatic)};
};

LinkSample lossOf(double ratio) {
    LinkSample sample;
    sample.lossRatio = ratio;
    return sample;
}

msg::ReceiverReport reportAt(std::uint64_t ms, std::uint64_t expected, std::uint64_t lost,
                             std::uint64_t bytes) {
    msg::ReceiverReport report;
    report.at = ms * 1'000;
    report.expected = expected;
    report.lost = lost;
    report.bytes = bytes;
    return report;
}

} // namespace

TEST_F(QualityTest, ComecaNaReferencia) {
    EXPECT_EQ(controller.target().video, (Size{1920, 1080}));
    EXPECT_EQ(controller.target().fps, 60);
    EXPECT_EQ(controller.target().level, 0);
    EXPECT_EQ(controller.target().cause, Reason::None);
}

TEST_F(QualityTest, PerdaAcimaDeUmPorCentoSoReduzAposDoisSegundos) {
    run(Micros{1'900'000}, lossOf(0.02));
    EXPECT_EQ(controller.target().level, 0);
    run(Micros{400'000}, lossOf(0.02));
    EXPECT_EQ(controller.target().level, 1);
    EXPECT_EQ(controller.target().cause, Reason::Congestion);
}

TEST_F(QualityTest, PerdaContinuaParaNaContingenciaDoPrdSemDesabarATaxa) {
    run(Micros{60'000'000}, lossOf(0.02));
    EXPECT_EQ(controller.target().video, (Size{1280, 720}));
    EXPECT_EQ(controller.target().fps, 30);
    EXPECT_GE(controller.target().bitrate, 4'000'000U);
}

TEST_F(QualityTest, RedeDeOitoMegabitsNaoAcumulaAtrasoERecupera) {
    // T08: a rede cai para 8 Mb/s com 2% de perda e depois volta ao normal.
    runLink(Micros{3'000'000}, 8e6, 0.02);
    EXPECT_LT(worstQueue, Micros{400'000});
    // Passado o susto inicial, a fila permanece curta.
    worstQueue = Micros{0};
    runLink(Micros{40'000'000}, 8e6, 0.02);
    EXPECT_LT(worstQueue, Micros{60'000});
    EXPECT_EQ(controller.target().level, 3);
    EXPECT_EQ(controller.target().cause, Reason::Congestion);

    runLink(Micros{60'000'000}, 50e6, 0.001);
    EXPECT_EQ(controller.target().level, 0);
    EXPECT_GT(controller.target().bitrate, 19'000'000U);
    EXPECT_EQ(controller.target().cause, Reason::None);
    EXPECT_EQ(noticeChanges, 2); // o aviso aparece uma vez e some uma vez
}

TEST_F(QualityTest, CodificadorQueNaoObedeceNaoEncheAFila) {
    // Conteúdo que não comprime mais: o codificador continua mandando 17 Mb/s, peça-se o que for.
    stubborn = 17e6;
    runLink(Micros{2'000'000}, 50e6);
    EXPECT_EQ(controller.limit().bps, 0U);
    runLink(Micros{1'000'000}, 8e6);
    EXPECT_LT(worstQueue, Micros{400'000});
    EXPECT_NEAR(controller.limit().bps, 8e6, 1e6);
    worstQueue = Micros{0};
    runLink(Micros{40'000'000}, 8e6);
    EXPECT_LT(worstQueue, Micros{100'000});
}

TEST_F(QualityTest, LimiteDeEnvioSomeDepoisQueARedeVolta) {
    runLink(Micros{10'000'000}, 8e6);
    ASSERT_GT(controller.limit().bps, 0U);
    runLink(Micros{60'000'000}, 50e6);
    EXPECT_EQ(controller.limit().bps, 0U);
    EXPECT_EQ(controller.target().level, 0);
}

TEST_F(QualityTest, SolucoDaRedeSemFioNaoEnsinaNada) {
    // O sinal some por 200 ms e depois tudo chega de uma vez.
    LinkSample stalled;
    stalled.queueDelay = Micros{150'000};
    stalled.receivedBps = 0;
    stalled.sentBps = 20e6;
    run(Micros{200'000}, stalled);
    EXPECT_EQ(controller.limit().bps, 0U);
    LinkSample burst;
    burst.queueDelay = Micros{60'000};
    burst.receivedBps = 40e6;
    burst.sentBps = 20e6;
    run(kStep, burst);
    run(kStep, {});
    EXPECT_EQ(controller.limit().bps, 0U);
    EXPECT_EQ(controller.target().bitrate, 20'000'000U); // fila que se desfaz não pede corte
}

TEST_F(QualityTest, LimiteDeUmSolucoLongoSomeEmMenosDeUmSegundo) {
    // Meio segundo sem sinal já parece falta de banda, mas a primeira prova mostra que não era.
    LinkSample stalled;
    stalled.queueDelay = Micros{150'000};
    stalled.receivedBps = 0;
    stalled.sentBps = 20e6;
    run(Micros{500'000}, stalled);
    EXPECT_GT(controller.limit().bps, 0U);
    EXPECT_LT(controller.target().bitrate, 5'000'000U);
    LinkSample clear;
    clear.receivedBps = clear.sentBps = 1e6;
    run(Micros{900'000}, clear);
    EXPECT_EQ(controller.limit().bps, 0U);
    EXPECT_EQ(controller.target().bitrate, 20'000'000U);
    EXPECT_EQ(noticeChanges, 0); // um aviso que dura um instante ninguém consegue ler
}

TEST_F(QualityTest, RedeQueEncheDeNovoEmCadaProvaELentaMesmo) {
    runLink(Micros{6'000'000}, 8e6);
    EXPECT_LE(controller.target().bitrate, 8'000'000U);
    // Mesmo com a rede livre de novo, a taxa volta aos poucos: ela já fracassou duas vezes.
    runLink(Micros{500'000}, 50e6);
    EXPECT_LT(controller.target().bitrate, 10'000'000U);
    // Uma queda muito depois é outra história, e recebe o benefício da dúvida outra vez.
    runLink(Micros{90'000'000}, 50e6);
    ASSERT_EQ(controller.limit().bps, 0U);
    LinkSample choked;
    choked.queueDelay = Micros{60'000};
    choked.receivedBps = 5e6;
    choked.sentBps = 20e6;
    run(Micros{400'000}, choked);
    EXPECT_LT(controller.target().bitrate, 5'000'000U);
    LinkSample clear;
    clear.receivedBps = clear.sentBps = 5e6;
    run(Micros{600'000}, clear);
    EXPECT_GT(controller.target().bitrate, 19'000'000U);
}

TEST_F(QualityTest, MedidaQueAtravessaUmBuracoNosRelatoriosNaoVale) {
    LinkSample stalled;
    stalled.stalled = true;
    stalled.queueDelay = Micros{400'000};
    stalled.receivedBps = 2e6;
    stalled.sentBps = 3e6;
    run(kStep, stalled);
    stalled.receivedBps = stalled.sentBps;
    run(kStep, stalled);
    EXPECT_EQ(controller.limit().bps, 0U);
    EXPECT_EQ(controller.target().bitrate, 20'000'000U);
}

TEST_F(QualityTest, SilencioEncerraAPausa) {
    LinkSample full;
    full.queueDelay = Micros{180'000};
    full.receivedBps = 8e6;
    full.sentBps = 20e6;
    full.inFlight = 600'000;
    run(kStep, full);
    ASSERT_GT(controller.limit().drainedAt, now + Micros{400'000});
    // O roteador descartou o resto: a conta nunca fecharia, e nada mais está a caminho.
    full.sentBps = full.receivedBps = 0;
    full.silent = true;
    run(kStep, full);
    EXPECT_LE(controller.limit().drainedAt, now);
}

TEST_F(QualityTest, CorteParteDoQueOConteudoRealmenteUsa) {
    // A fila cresce com 5 Mb/s. Reduzir de 20 para 18 Mb/s um limite que ninguém alcança não ajuda.
    LinkSample shared;
    shared.queueDelay = Micros{50'000};
    shared.receivedBps = shared.sentBps = 5e6;
    run(kStep, shared);
    EXPECT_LT(controller.target().bitrate, 5'000'000U);
}

TEST_F(QualityTest, FilaGraveSeguraOEnvioAntesDeMexerNaTaxa) {
    LinkSample growing;
    growing.queueDelay = Micros{60'000};
    growing.receivedBps = 12e6;
    growing.sentBps = 20e6;
    run(kStep, growing);
    EXPECT_EQ(controller.limit().drainedAt, Micros{0});
    growing.queueDelay = Micros{180'000};
    growing.receivedBps = 8e6;
    growing.inFlight = 300'000;
    run(kStep, growing);
    // Segurar o envio age na hora; a taxa só muda quando fica claro que não é um soluço do sinal.
    EXPECT_GT(controller.limit().drainedAt, now);
    EXPECT_LE(controller.limit().bps, 8'000'000U);
    EXPECT_EQ(controller.target().bitrate, 20'000'000U);
    run(Micros{300'000}, growing);
    EXPECT_LE(controller.target().bitrate, 8'000'000U);
}

TEST_F(QualityTest, FilaDeQuemEnviaPedeOutroDegrau) {
    // Um codificador que não obedece à taxa: a rede fica livre, mas cada quadro espera o anterior.
    LinkSample crowded;
    crowded.receivedBps = crowded.sentBps = 8e6;
    crowded.sendWait = Micros{60'000};
    for (int i = 0; i < 10; ++i) {
        run(kStep, crowded);
        run(kStep, {});
    }
    EXPECT_EQ(controller.target().level, 0);
    run(Micros{200'000}, crowded);
    EXPECT_EQ(controller.target().level, 1);
    EXPECT_EQ(controller.target().cause, Reason::Congestion);
}

TEST_F(QualityTest, UmQuadroGrandeDeVezEmQuandoNaoReduzNada) {
    LinkSample page;
    page.sendWait = Micros{90'000};
    for (int i = 0; i < 30; ++i) {
        run(kStep, page);
        run(Micros{900'000}, {});
    }
    EXPECT_EQ(controller.target().level, 0);
    EXPECT_EQ(controller.target().bitrate, 20'000'000U);
}

TEST_F(QualityTest, EsperaExatamenteOQueFaltaChegar) {
    LinkSample full;
    full.queueDelay = Micros{150'000};
    full.receivedBps = 8e6;
    full.sentBps = 20e6;
    full.inFlight = 300'000;
    run(kStep, full);
    EXPECT_EQ(controller.limit().drainedAt, now + Micros{300'000});
    // O par ainda vê a fila crescer, porque são os últimos pacotes que mais esperaram. O que conta
    // é quanto falta.
    full.queueDelay = Micros{280'000};
    full.inFlight = 80'000;
    run(kStep, full);
    EXPECT_EQ(controller.limit().drainedAt, now + Micros{80'000});
}

TEST_F(QualityTest, ContaQueNuncaFechaNaoPrendeAImagem) {
    LinkSample full;
    full.queueDelay = Micros{280'000};
    full.receivedBps = 8e6;
    full.sentBps = 20e6;
    full.inFlight = 1e30;
    int free = 0;
    for (int i = 0; i < 300; ++i) {
        run(kStep, full);
        EXPECT_LE(controller.limit().drainedAt, now + Micros{1'000'000});
        free += now >= controller.limit().drainedAt ? 1 : 0;
    }
    EXPECT_GT(free, 30);
}

TEST_F(QualityTest, SemPerdaAproveitaQuaseTodaARede) {
    runLink(Micros{10'000'000}, 8e6);
    worstQueue = Micros{0};
    double carried = 0;
    for (int i = 0; i < 300; ++i) {
        runLink(kStep, 8e6);
        carried += controller.target().bitrate;
    }
    EXPECT_GT(carried / 300, 6.5e6);
    EXPECT_LT(worstQueue, Micros{100'000});
    // Menos da metade da taxa de referência já aparece na imagem, e a pessoa sabe por quê.
    EXPECT_EQ(controller.target().cause, Reason::Congestion);
}

TEST_F(QualityTest, NaoOscilaQuandoARedeSoComportaUmDegrau) {
    runLink(Micros{30'000'000}, 3.5e6);
    levelChanges = 0;
    runLink(Micros{180'000'000}, 3.5e6);
    EXPECT_EQ(levelChanges, 0);
}

TEST_F(QualityTest, QuedaBrutalDaRedeEsvaziaAFilaEmPoucosSegundos) {
    runLink(Micros{4'000'000}, 2e6);
    worstQueue = Micros{0};
    runLink(Micros{10'000'000}, 2e6);
    EXPECT_LT(worstQueue, Micros{100'000});
}

TEST_F(QualityTest, TrafegoDeOutrosNaoDerrubaATaxaDeUmaTelaQuaseParada) {
    // A fila existe, mas tudo o que se manda chega: a rede está ocupada com outra coisa.
    LinkSample shared;
    shared.queueDelay = Micros{150'000};
    shared.receivedBps = 200'000;
    shared.sentBps = 200'000;
    run(Micros{300'000}, shared);
    EXPECT_GT(controller.target().bitrate, 14'000'000U);
    EXPECT_EQ(controller.limit().drainedAt, Micros{0});
}

TEST_F(QualityTest, RelatorioAbsurdoNaoDesligaOControle) {
    LinkSample shared;
    shared.queueDelay = Micros{4'000'000'000};
    shared.receivedBps = shared.sentBps = 1e6;
    run(kStep, shared);
    const std::uint32_t before = controller.target().bitrate;
    shared.queueDelay = Micros{60'000};
    run(Micros{1'500'000}, shared);
    EXPECT_LT(controller.target().bitrate, before);
}

TEST_F(QualityTest, SobeUmDegrauPorVezDepoisDeQuinzeSegundos) {
    run(Micros{12'000'000}, lossOf(0.05));
    ASSERT_EQ(controller.target().level, 3);
    run(Micros{14'000'000}, {});
    EXPECT_EQ(controller.target().level, 3);
    run(Micros{2'000'000}, {});
    EXPECT_EQ(controller.target().level, 2);
}

TEST_F(QualityTest, SolucoDaRedeNaoRecomecaAContagem) {
    run(Micros{12'000'000}, lossOf(0.05));
    LinkSample hiccup;
    hiccup.queueDelay = Micros{60'000};
    // Meio segundo de fila a cada cinco, como em uma rede sem fio comum.
    for (int i = 0; i < 10; ++i) {
        run(Micros{4'500'000}, {});
        run(Micros{500'000}, hiccup);
    }
    EXPECT_EQ(controller.target().level, 0);
}

TEST_F(QualityTest, SubidaQueFracassaEsperaMaisNaProximaVez) {
    // Este computador só dá conta do segundo degrau.
    const auto second = [&] {
        LinkSample sample;
        sample.encodeLoad = controller.target().level == 0 ? 1.2 : 0.5;
        run(Micros{1'000'000}, sample);
        return controller.target().level;
    };
    for (int i = 0; i < 3; ++i) second();
    ASSERT_EQ(controller.target().level, 1);
    EXPECT_EQ(controller.target().cause, Reason::Performance);
    int seconds = 0;
    while (second() != 0) ++seconds;
    EXPECT_NEAR(seconds, 15, 2);
    while (second() == 0) {
    }
    // O processador continua igual: insistir a cada meio minuto só faria a imagem oscilar.
    seconds = 0;
    while (second() != 0) ++seconds;
    EXPECT_NEAR(seconds, 300, 5);
}

TEST_F(QualityTest, ProcessadorQueFicaLivreDevolveANitidezLogo) {
    double busy = 1.0; // outro programa ocupa a máquina
    const auto second = [&] {
        LinkSample sample;
        sample.encodeLoad = controller.target().level == 0 ? 1.2 * busy : 0.6 * busy;
        run(Micros{1'000'000}, sample);
        return controller.target().level;
    };
    for (int i = 0; i < 120; ++i) second();
    ASSERT_EQ(controller.target().level, 1);
    EXPECT_LE(levelChanges, 3); // desceu, tentou uma vez e desistiu
    busy = 0.6;
    int seconds = 0;
    while (second() != 0) ++seconds;
    EXPECT_LE(seconds, 10);
    EXPECT_EQ(controller.target().cause, Reason::None);
}

TEST_F(QualityTest, ReducaoPeloProcessadorNaoEAtribuidaARede) {
    LinkSample overloaded;
    overloaded.encodeLoad = 1.2;
    run(Micros{5'000'000}, overloaded);
    ASSERT_GE(controller.target().level, 2);
    for (int i = 0; i < 600; ++i) {
        run(kStep, {});
        EXPECT_NE(controller.target().cause, Reason::Congestion);
    }
    EXPECT_EQ(controller.target().level, 0);
}

TEST_F(QualityTest, TemperaturaCriticaImpoeOMenorDegrauEVoltaDevagar) {
    EXPECT_TRUE(controller.setThermal(now, 4));
    EXPECT_EQ(controller.target().level, 3);
    EXPECT_EQ(controller.target().cause, Reason::Thermal);
    run(Micros{40'000'000}, {});
    EXPECT_EQ(controller.target().level, 3);
    controller.setThermal(now, 0);
    run(Micros{16'000'000}, {});
    EXPECT_EQ(controller.target().level, 2);
}

TEST_F(QualityTest, TrocarDePerfilComAparelhoQuenteNaoPrendeAQualidade) {
    controller.setThermal(now, 4);
    controller.reconfigure({1920, 1080}, 20'000'000, screenLevels(QualityProfile::Reading));
    EXPECT_EQ(controller.target().level, 2);
    controller.setThermal(now, 0);
    run(Micros{32'000'000}, {});
    EXPECT_EQ(controller.target().level, 0);
}

TEST(LinkMeter, UmPacotePerdidoNaoPareceUmaRedeRuim) {
    LinkMeter meter;
    for (std::uint64_t i = 0; i <= 50; ++i) {
        // Vinte e cinco pacotes a cada 100 ms, como na contingência, e um perdido no meio.
        const auto sample =
            meter.add(reportAt(i * 100, i * 25, i >= 20 ? 1 : 0, i * 25'000), 0, {});
        ASSERT_TRUE(sample);
        EXPECT_LT(sample->lossRatio, 0.01);
        EXPECT_LT(sample->burstLoss, 0.10);
    }
}

TEST(LinkMeter, PerdaConstanteEVazaoAparecem) {
    LinkMeter meter;
    std::optional<LinkSample> sample;
    for (std::uint64_t i = 0; i <= 30; ++i) {
        sample = meter.add(reportAt(i * 100, i * 100, i * 2, i * 100'000), i * 125'000, {});
    }
    ASSERT_TRUE(sample);
    EXPECT_NEAR(sample->lossRatio, 0.02, 0.001);
    EXPECT_NEAR(sample->receivedBps, 8e6, 1e5);
    EXPECT_NEAR(sample->sentBps, 10e6, 1e5);
}

TEST(LinkMeter, PerdaAnteriorAoSilencioNaoContaComoDeAgora) {
    LinkMeter meter;
    (void)meter.add(reportAt(0, 100, 0, 100'000), 0, {});
    ASSERT_TRUE(meter.add(reportAt(50, 200, 0, 200'000), 0, {}));
    const auto silent = meter.add(reportAt(100, 200, 0, 200'000), 0, {});
    ASSERT_TRUE(silent);
    EXPECT_TRUE(silent->silent);
    // O primeiro pacote depois da pausa revela os trezentos que o roteador tinha descartado.
    const auto first = meter.add(reportAt(150, 510, 300, 210'000), 0, {});
    ASSERT_TRUE(first);
    EXPECT_EQ(first->burstLoss, 0.0);
    EXPECT_GT(first->lossRatio, 0.01); // na conta geral, a perda continua aparecendo
    const auto next = meter.add(reportAt(200, 610, 350, 260'000), 0, {});
    ASSERT_TRUE(next);
    EXPECT_GT(next->burstLoss, 0.4);
}

TEST(LinkMeter, BuracoNosRelatoriosFicaMarcado) {
    LinkMeter meter;
    for (const std::uint64_t at : {0, 50, 100, 150}) {
        const auto sample = meter.add(reportAt(at, at, 0, at * 1'000), 0, {});
        ASSERT_TRUE(sample);
        EXPECT_FALSE(sample->stalled);
    }
    EXPECT_TRUE(meter.add(reportAt(650, 200, 0, 200'000), 0, {})->stalled);
    EXPECT_TRUE(meter.add(reportAt(700, 250, 0, 250'000), 0, {})->stalled);
    EXPECT_FALSE(meter.add(reportAt(750, 300, 0, 300'000), 0, {})->stalled);
}

TEST(LinkMeter, ContaOQueAindaEstaNoCaminho) {
    LinkMeter meter;
    std::optional<LinkSample> sample;
    // Os três primeiros pacotes se perderam: quem recebe nunca soube deles.
    for (std::uint64_t i = 1; i <= 20; ++i) {
        sample = meter.add(reportAt(i * 50, i * 100, 0, i * 120'000), 0, {.packets = i * 100 + 3});
        ASSERT_TRUE(sample);
        EXPECT_DOUBLE_EQ(sample->inFlight, 0.0);
    }
    // A rede cai: saem outros cem e só chegam trinta e cinco.
    sample = meter.add(reportAt(1'050, 2'035, 0, 2'035 * 1'200), 0, {.packets = 2'103});
    ASSERT_TRUE(sample);
    EXPECT_NEAR(sample->inFlight, 65 * 1'200, 1);
}

TEST(LinkMeter, RajadaQueTerminouNaoPareceFaltaDeBanda) {
    LinkMeter meter;
    // Uma janela se abre em 300 ms e depois a tela para: o que saiu chegou.
    for (std::uint64_t i = 0; i <= 20; ++i) {
        const std::uint64_t sent = std::min<std::uint64_t>(i, 3) * 250'000;
        const std::uint64_t arrived = i == 0 ? 0 : std::min<std::uint64_t>(i - 1, 3) * 250'000;
        const auto sample = meter.add(reportAt(i * 100, i * 10, 0, arrived), sent, {});
        ASSERT_TRUE(sample);
        // Só depois dos primeiros instantes o que ainda está no caminho deixa de pesar.
        if (i > 4) {
            EXPECT_GE(sample->receivedBps, sample->sentBps);
        }
    }
}

TEST(LinkMeter, RelatorioPerdidoNaoEscondeAPerda) {
    LinkMeter meter;
    (void)meter.add(reportAt(0, 0, 0, {}), 0, {});
    const auto sample = meter.add(reportAt(1'500, 1'500, 300, 1'000'000), 0, {});
    ASSERT_TRUE(sample);
    EXPECT_NEAR(sample->burstLoss, 0.2, 0.001);
}

TEST(LinkMeter, RelatorioAtrasadoOuForjadoEIgnorado) {
    LinkMeter meter;
    ASSERT_TRUE(meter.add(reportAt(200, 100, 5, 1'000), 0, {}));
    EXPECT_FALSE(meter.add(reportAt(100, 50, 5, 500), 0, {}));
    EXPECT_FALSE(meter.add(reportAt(200, 100, 5, 1'000), 0, {}));
    EXPECT_FALSE(meter.add(reportAt(300, 100, 4, 1'000), 0, {}));
    EXPECT_FALSE(meter.add(reportAt(300, 99, 5, 1'000), 0, {}));
    EXPECT_TRUE(meter.add(reportAt(300, 100, 5, 1'000), 0, {}));
}

TEST(QualityProfiles, LeituraPreservaPixelsEFluidezPreservaMovimento) {
    for (const VideoLevel& level : screenLevels(QualityProfile::Reading)) {
        EXPECT_DOUBLE_EQ(level.scale, 1.0);
        EXPECT_GE(level.fps, 30); // a seção 6 do PRD aceita cair só até 30
    }
    const auto fluid = screenLevels(QualityProfile::Fluidity);
    for (std::size_t i = 0; i + 1 < fluid.size(); ++i) EXPECT_EQ(fluid[i].fps, 60);
    for (const auto profile :
         {QualityProfile::Automatic, QualityProfile::Reading, QualityProfile::Fluidity}) {
        const auto levels = screenLevels(profile);
        // Três subidas: 60 s, mesmo que a primeira precise esperar 30.
        EXPECT_LE(levels.size(), 4U);
        for (std::size_t i = 1; i < levels.size(); ++i) {
            EXPECT_GT(levels[i].maxRate, levels[i - 1].minRate);
        }
    }
}

TEST(QualityProfiles, TaxaDoPainelLimitaAEscadaSemPassarDoPiso) {
    const auto rates = [](std::int32_t panelHz) {
        std::vector<std::int32_t> result;
        for (const VideoLevel& level : screenLevels(QualityProfile::Automatic, panelHz)) {
            result.push_back(level.fps);
        }
        return result;
    };
    EXPECT_EQ(rates(53), (std::vector<std::int32_t>{53, 53, 30, 30}));
    EXPECT_EQ(rates(120), (std::vector<std::int32_t>{60, 60, 30, 30}));
    EXPECT_EQ(rates(1), (std::vector<std::int32_t>{30, 30, 30, 30}));
}

TEST(QualityProfiles, WebcamDesceDe1080Ate480) {
    const auto levels = cameraLevels(1080);
    ASSERT_EQ(levels.size(), 4U);
    EXPECT_NEAR(levels[1].scale * 1080, 720, 0.5);
    EXPECT_NEAR(levels[3].scale * 1080, 480, 0.5);
    EXPECT_EQ(cameraLevels(720).size(), 3U);
}

TEST(QualityProfiles, TaxasDeReferenciaFicamNasFaixasDoPrd) {
    const auto mbps = [](Size s, int fps, RouteKind r) {
        return referenceBitrate(s, fps, r) / 1e6;
    };
    EXPECT_NEAR(mbps({1920, 1080}, 60, RouteKind::Lan), 20, 0.1);
    EXPECT_NEAR(mbps({1920, 1080}, 60, RouteKind::Usb), 32, 0.1);
    EXPECT_GE(mbps({2560, 1600}, 60, RouteKind::Lan), 30);
    EXPECT_LE(mbps({2560, 1600}, 60, RouteKind::Usb), 60);
    EXPECT_GE(mbps({1280, 720}, 30, RouteKind::Lan), 4);
    EXPECT_LE(mbps({1280, 720}, 30, RouteKind::Lan), 8);
}

TEST(FrameLimiter, QuadrosIrregularesPassamQuandoAMediaCabe) {
    // Um quadro atrasado e o seguinte no horário, como entrega um compositor ocupado.
    FrameLimiter limiter;
    Micros now{1'000'000};
    for (int i = 0; i < 600; ++i) {
        now += Micros{i % 2 == 0 ? 25'000 : 8'400};
        ASSERT_TRUE(limiter.ready(now, Micros{16'666})) << i;
        limiter.take(now, Micros{16'666});
    }
}

TEST(FrameLimiter, DizQuandoAbreAProximaVaga) {
    constexpr Micros kInterval{18'000};
    FrameLimiter limiter;
    limiter.take(Micros{100'000}, kInterval);
    limiter.take(Micros{101'000}, kInterval); // dois quase juntos: um na tela e um à espera
    EXPECT_FALSE(limiter.ready(Micros{102'000}, kInterval));
    EXPECT_EQ(limiter.opens(kInterval), Micros{118'000});
    EXPECT_TRUE(limiter.ready(limiter.opens(kInterval), kInterval));
}

TEST(FrameLimiter, FonteMaisRapidaEReduzidaAoRitmoPedido) {
    for (const int source : {60, 90, 144}) {
        FrameLimiter limiter;
        int passed = 0;
        Micros last{0};
        for (int i = 0; i < source * 10; ++i) {
            const Micros now{1'000'000 + 1'000'000LL * i / source};
            if (!limiter.ready(now, Micros{33'333})) continue;
            limiter.take(now, Micros{33'333});
            EXPECT_LE(now - last, passed > 0 ? Millis{51} : now) << source;
            last = now;
            ++passed;
        }
        EXPECT_NEAR(passed, 300, 2) << source;
    }
}

namespace {

// Repete a cada 16 ms, como a captura, e conta quantas repetições seguiriam em um intervalo.
int repeatsBetween(StillImage& image, Millis from, Millis to) {
    int sent = 0;
    for (Micros now = from; now < Micros{to}; now += Millis{16}) {
        if (!image.repeatDue(now)) continue;
        image.repeated(now);
        ++sent;
    }
    return sent;
}

// A tela quieta, com cada pedido devido sendo feito.
int requestsBetween(MissedImage& image, Millis from, Millis to) {
    int requests = 0;
    for (Micros now = from; now < Micros{to}; now += Millis{16}) {
        image.delivered(now, false);
        if (!image.due(now)) continue;
        image.asked(now);
        ++requests;
    }
    return requests;
}

} // namespace

TEST(StillImage, MudancaPequenaNaoOcupaOCodificador) {
    // Um cursor que pisca custa poucos bytes: a imagem já está nítida.
    StillImage image;
    image.changed(Millis{1'000});
    image.encoded(Millis{1'010}, 300, 41'000);
    EXPECT_NEAR(repeatsBetween(image, Millis{1'016}, Millis{2'000}), 9, 1);
}

TEST(StillImage, DepoisDeUmaMudancaPesadaRefinaEmRitmoCheioEDescansa) {
    StillImage image;
    image.changed(Millis{1'000});
    image.encoded(Millis{1'020}, 120'000, 41'000);
    EXPECT_EQ(repeatsBetween(image, Millis{1'008}, Millis{1'050}), 0); // pode vir outra imagem
    EXPECT_GE(repeatsBetween(image, Millis{1'050}, Millis{1'500}), 27);
    EXPECT_NEAR(repeatsBetween(image, Millis{1'530}, Millis{2'530}), 10, 1);
}

TEST(StillImage, EnquantoHaMovimentoNadaSeRepete) {
    StillImage image;
    for (int i = 0; i < 100; ++i) {
        const Micros now{1'000'000 + 41'667LL * i};
        image.changed(now);
        image.encoded(now + Millis{10}, 120'000, 41'000);
        ASSERT_FALSE(image.repeatDue(now + Millis{16})) << i;
        ASSERT_FALSE(image.repeatDue(now + Millis{32})) << i;
    }
}

TEST(StillImage, RefinoSemFimTemLimite) {
    StillImage image;
    image.changed(Millis{1'000});
    int sent = 0;
    for (Micros now = Millis{1'000}; now < Micros{Millis{5'000}}; now += Millis{16}) {
        if (!image.repeatDue(now)) continue;
        image.repeated(now);
        image.encoded(now, 120'000, 41'000); // nunca se dá por satisfeito
        ++sent;
    }
    EXPECT_LT(sent, 110); // um segundo em ritmo cheio e o resto a dez por segundo
}

TEST(StillImage, PedidoDoOutroLadoNaoEsperaOProximoSinalDeVida) {
    StillImage image;
    image.changed(Millis{1'000});
    EXPECT_FALSE(image.repeatDue(Millis{1'016}));
    image.hurry();
    EXPECT_TRUE(image.repeatDue(Millis{1'016}));
}

TEST(MissedImage, SemAtrasoNadaEPedido) {
    MissedImage image;
    image.delivered(Millis{1'000}, true);
    EXPECT_EQ(requestsBetween(image, Millis{1'016}, Millis{60'000}), 0);
}

TEST(MissedImage, DepoisDeUmAtrasoEsperaATelaSeAquietar) {
    MissedImage image;
    image.delivered(Millis{1'000}, true);
    for (int i = 0; i < 100; ++i) {
        const Micros now{1'100'000 + 16'000LL * i};
        image.delivered(now, true);
        ASSERT_FALSE(image.due(now)) << i; // a imagem seguinte já traz tudo
    }
    EXPECT_EQ(requestsBetween(image, Millis{2'700}, Millis{2'980}), 0);
    EXPECT_EQ(requestsBetween(image, Millis{2'980}, Millis{3'100}), 1);
}

TEST(MissedImage, ARespostaEncerraADuvida) {
    MissedImage image;
    image.delivered(Millis{1'000}, true);
    image.delivered(Millis{1'100}, false);
    EXPECT_EQ(requestsBetween(image, Millis{1'116}, Millis{1'420}), 1);
    image.delivered(Millis{1'470}, true); // atender ao pedido parou a captura por um instante
    EXPECT_EQ(requestsBetween(image, Millis{1'486}, Millis{60'000}), 0);
    image.delivered(Millis{60'100}, false);
    EXPECT_EQ(requestsBetween(image, Millis{60'116}, Millis{60'420}), 1);
}

TEST(MissedImage, NoMeioDeUmEngasgoEsperaPassar) {
    MissedImage image;
    image.delivered(Millis{1'000}, true);
    for (int i = 1; i <= 8; ++i) {
        const Micros now = Millis{1'000 + 130 * i};
        image.delivered(now, false);
        ASSERT_FALSE(image.due(now)) << i; // a resposta poderia se perder do mesmo jeito
    }
    EXPECT_EQ(requestsBetween(image, Millis{2'056}, Millis{2'340}), 0);
    EXPECT_EQ(requestsBetween(image, Millis{2'340}, Millis{2'400}), 1);
}

TEST(MissedImage, SobrecargaSemFimPedeDeTemposEmTempos) {
    MissedImage image;
    image.delivered(Millis{1'000}, true);
    int requests = 0;
    for (Micros now = Millis{1'050}; now < Micros{Millis{11'000}}; now += Millis{50}) {
        image.delivered(now, false); // toda repetição chega atrasada
        if (!image.due(now)) continue;
        image.asked(now);
        now += Millis{50};
        image.delivered(now, true);
        ++requests;
    }
    EXPECT_NEAR(requests, 4, 1);
}

TEST(MissedImage, SemRespostaInsisteEDesiste) {
    MissedImage image;
    image.delivered(Millis{1'000}, true);
    image.delivered(Millis{1'100}, false);
    EXPECT_EQ(requestsBetween(image, Millis{1'116}, Millis{60'000}), 3);
}
