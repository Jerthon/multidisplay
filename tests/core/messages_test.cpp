// Mensagens de controle: ida e volta, limites de cada campo e nomes que tentam enganar a pessoa.
#include <string>

#include <gtest/gtest.h>

#include "md/core/messages.hpp"

using namespace md;

namespace {

BytesView view(const std::string& text) {
    return {reinterpret_cast<const std::uint8_t*>(text.data()), text.size()};
}

template <class T>
T roundTrip(const T& message) {
    const auto decoded = msg::decodeSession(msg::encode(msg::SessionMessage(message)));
    EXPECT_TRUE(decoded);
    return std::get<T>(*decoded);
}

// Se o texto de uma apresentação passa pela leitura.
bool greets(const std::string& name, const std::string& intent) {
    const std::string text = R"({"type":"link.hello","protocol":1,"app":"1","name":")" + name +
                             R"(","intent":")" + intent + R"(","token":"","resume":false})";
    return msg::decodeLink(view(text)).has_value();
}

} // namespace

TEST(Messages, IdaEVoltaPreservaOsCampos) {
    msg::DeviceCapabilities device;
    device.panel = {2560, 1600};
    device.densityDpi = 320;
    device.maxTouches = 10;
    device.decoder = {{4096, 2160}, 60, true};
    device.encoder = {{1920, 1080}, 30, true};
    device.frontCamera = true;
    const auto copy = roundTrip(device);
    EXPECT_EQ(copy.panel, device.panel);
    EXPECT_EQ(copy.decoder.maxSize, device.decoder.maxSize);
    EXPECT_TRUE(copy.frontCamera);
    EXPECT_FALSE(copy.backCamera);

    const auto update =
        roundTrip(msg::FeatureUpdate{Feature::Camera, FeatureState::Off, Reason::SensorBusy, 9});
    EXPECT_EQ(update.feature, Feature::Camera);
    EXPECT_EQ(update.reason, Reason::SensorBusy);
    EXPECT_EQ(update.epoch, 9U);
    EXPECT_FALSE(update.wanted);

    msg::HostCapabilities host;
    host.features = {Feature::Screen, Feature::Touch};
    host.speakersName = "MultiDisplay Speakers";
    EXPECT_EQ(roundTrip(host).features, host.features);
}

// Antes da primeira medida da tela, ou sem um dos codecs, o aparelho ainda precisa conectar.
TEST(Messages, ApresentacaoIncompletaDoAparelhoContinuaValendo) {
    const auto copy = roundTrip(msg::DeviceCapabilities{});
    EXPECT_FALSE(copy.panel.valid());
    EXPECT_FALSE(copy.decoder.maxSize.valid());
    EXPECT_FALSE(copy.encoder.maxSize.valid());
}

// Cada fabricante declara os limites do codec como quer, e o outro lado recusa o que sai da faixa.
TEST(Messages, ValorForaDaFaixaEAjustadoAntesDeSair) {
    msg::DeviceCapabilities device;
    device.decoder = {{16384, 16384}, 960, true};
    device.refreshHz = 0;
    const auto copy = roundTrip(device);
    EXPECT_EQ(copy.decoder.maxSize, (Size{8192, 8192}));
    EXPECT_EQ(copy.decoder.maxFps, 480);
    EXPECT_EQ(copy.refreshHz, 1);
}

TEST(Messages, FaseDeEnlaceNaoAceitaMensagemDeSessao) {
    const Bytes session =
        msg::encode(msg::SessionMessage(msg::FeatureRequest{Feature::Touch, true}));
    const Bytes link = msg::encode(msg::LinkMessage(msg::PairConfirm{true}));
    EXPECT_FALSE(msg::decodeLink(session));
    EXPECT_FALSE(msg::decodeSession(link));
    EXPECT_TRUE(msg::decodeLink(link));
}

TEST(Messages, IntencaoDesconhecidaERecusada) {
    using msg::Intent;
    for (const Intent intent :
         {Intent::Session, Intent::PairWithToken, Intent::PairWithCode, Intent::Standby}) {
        msg::LinkHello hello;
        hello.intent = intent;
        const auto copy = msg::decodeLink(msg::encode(msg::LinkMessage(hello)));
        ASSERT_TRUE(copy);
        EXPECT_EQ(std::get<msg::LinkHello>(*copy).intent, intent);
    }
    EXPECT_TRUE(greets("Tablet", "standby"));
    EXPECT_FALSE(greets("Tablet", "vigiar"));
}

TEST(Messages, RejeitaTiposFaixasECamposAusentes) {
    const auto rejects = [](const std::string& json) { return !msg::decodeSession(view(json)); };
    EXPECT_TRUE(rejects(""));
    EXPECT_TRUE(rejects("[]"));
    EXPECT_TRUE(rejects("{"));
    EXPECT_TRUE(rejects(R"({"type":"inexistente"})"));
    EXPECT_TRUE(rejects(R"({"type":"ping"})"));
    EXPECT_TRUE(rejects(R"({"type":"ping","t":-1})"));
    EXPECT_TRUE(rejects(R"({"type":"ping","t":"1"})"));
    const auto request = [&](const std::string& feature, const std::string& enable) {
        return rejects(R"({"type":"feature_request","feature":")" + feature + R"(","enable":)" +
                       enable + R"(,"reason":"background"})");
    };
    EXPECT_FALSE(request("touch", "true"));
    EXPECT_TRUE(request("root", "true"));
    EXPECT_TRUE(request("touch", "1"));
    EXPECT_TRUE(rejects(R"({"type":"panel","panel":{"w":0,"h":10},"dpi":1})"));
    EXPECT_TRUE(rejects(R"({"type":"panel","panel":{"w":99999,"h":10},"dpi":1})"));
    EXPECT_TRUE(rejects(R"({"type":"panel","panel":{"w":18446744073709551615,"h":1},"dpi":1})"));
    EXPECT_TRUE(rejects(R"({"type":"thermal","status":7})"));
    EXPECT_TRUE(rejects(R"({"type":"keyframe","stream":"control"})"));
    EXPECT_FALSE(rejects(R"({"type":"thermal","status":3})"));
}

// Quem ainda não foi atualizado não manda a marca, e a mensagem dele continua valendo.
TEST(Messages, MarcaAusenteValeMasErradaNao) {
    const auto read = [](const std::string& extra) {
        return msg::decodeSession(view(R"({"type":"feature_update","feature":"touch",)"
                                       R"("state":"off","reason":"none","epoch":1)" +
                                       extra + "}"));
    };
    const auto wanted = [&](const std::string& extra) {
        const auto message = read(extra);
        return message ? std::get<msg::FeatureUpdate>(*message).wanted : std::nullopt;
    };
    ASSERT_TRUE(read(""));
    EXPECT_EQ(wanted(""), std::nullopt);
    EXPECT_EQ(wanted(R"(,"wanted":true)"), true);
    EXPECT_EQ(wanted(R"(,"wanted":false)"), false);
    EXPECT_FALSE(read(R"(,"wanted":1)"));
    EXPECT_FALSE(read(R"(,"wanted":null)"));
}

TEST(Messages, LimitaTextosETamanhoTotal) {
    EXPECT_TRUE(greets(std::string(64, 'a'), "session"));
    EXPECT_FALSE(greets(std::string(65, 'a'), "session"));
    std::string huge = R"({"type":"ping","t":1,"x":")" + std::string(70'000, 'b') + "\"}";
    EXPECT_FALSE(msg::decodeSession(view(huge)));
}

TEST(Messages, NomeComUtf8InvalidoNaoDerrubaOProcesso) {
    msg::LinkHello hello;
    hello.appVersion = "1";
    hello.displayName = "ruim\xFF\xFE";
    const auto decoded = msg::decodeLink(msg::encode(msg::LinkMessage(hello)));
    ASSERT_TRUE(decoded);
}

TEST(Messages, LimpezaDeNomesPreservaTextoERemoveDisfarces) {
    EXPECT_EQ(msg::sanitizeLabel("Tablet da Conceição 😀 日本"), "Tablet da Conceição 😀 日本");
    // Controle, inversão de direção, espaço invisível, marca árabe, BOM e etiqueta invisível.
    EXPECT_EQ(msg::sanitizeLabel("a\n\x7F\u0085\u202E\u200B\u061C\uFEFF\U000E0041b"), "ab");
    // Forma longa de "/", metade de par substituto, byte solto e sequência cortada.
    EXPECT_EQ(msg::sanitizeLabel("a\xC0\xAF\xED\xA0\x80\xFF\xE2\x80"), "a");
}

// Achado por fuzz_text: sem o controle do meio, os pedaços formavam uma inversão de direção.
TEST(Messages, LimpezaDeNomesNaoMontaDisfarceComOsPedacos) {
    EXPECT_EQ(msg::sanitizeLabel("\xE2\x01\x80\xAE"), "");
    EXPECT_EQ(msg::sanitizeLabel(std::string_view("\xC2\xC2\0\xC2:", 5)), ":");
}

TEST(Messages, NomeLongoECortadoEmUmaLetraInteiraESeguePeloFio) {
    std::string typed;
    while (typed.size() < 80) typed += "ж"; // quarenta letras, com dois bytes cada
    const std::string kept = msg::sanitizeLabel(typed);
    EXPECT_EQ(kept.size(), 62U);
    EXPECT_TRUE(typed.starts_with(kept));
    msg::LinkWelcome welcome;
    welcome.displayName = kept;
    EXPECT_TRUE(msg::decodeLink(msg::encode(msg::LinkMessage(welcome))));
}

TEST(Messages, AninhamentoProfundoERejeitado) {
    EXPECT_FALSE(msg::decodeSession(view(std::string(60'000, '['))));
}
