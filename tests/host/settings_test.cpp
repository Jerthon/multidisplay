// Ajustes do computador: ida e volta, arquivo danificado e valores fora da faixa.
#include <gtest/gtest.h>

#include "md/host/settings.hpp"

using namespace md;

TEST(SettingsTest, IdaEVoltaPreservaTudo) {
    HostSettings settings;
    settings.displayName = "PC da sala";
    settings.touchWithScreen = false;
    settings.startScreen = false;
    settings.rememberScreen = true;
    settings.maxShortSide = 1600;
    settings.networkInterface = "enp6s0";
    settings.devices["ab"] = {QualityProfile::Reading,
                              Orientation::Portrait,
                              Placement{1.5, Spot{Side::Left, Align::End, -12.5, "DP-1"}},
                              true,
                              2,
                              "a1b2c3"};
    settings.devices["cd"] = {};
    EXPECT_EQ(settingsFromJson(toJson(settings)), settings);
}

TEST(SettingsTest, ArquivoDanificadoViraPadrao) {
    for (const char* text : {"", "{", "[]", "null", R"({"maxShortSide":"x","devices":[]})",
                             R"({"maxShortSide":999999,"touchWithScreen":7})"}) {
        EXPECT_EQ(settingsFromJson(text), HostSettings{}) << text;
    }
}

TEST(SettingsTest, EscalaForaDaFaixaELimitada) {
    const HostSettings settings =
        settingsFromJson(R"({"devices":{"ab":{"side":"above","align":"center","scale":900}}})");
    ASSERT_EQ(settings.devices.size(), 1U);
    EXPECT_EQ(settings.devices.at("ab").placement,
              (Placement{3.0, Spot{Side::Above, Align::Center}}));
}

// Até a versão 0.1.2 só o lado era guardado. Ele não pode virar um ponto que a pessoa não escolheu.
TEST(SettingsTest, LadoSemAlinhamentoContinuaSendoSoOLado) {
    const HostSettings settings =
        settingsFromJson(R"({"devices":{"ab":{"side":"below","scale":1.25}}})");
    const auto placement = settings.devices.at("ab").placement;
    EXPECT_EQ(placement, (Placement{1.25, Spot{Side::Below}}));
    EXPECT_EQ(settingsFromJson(toJson(settings)), settings);
}

// Dois aparelhos com o mesmo número teriam câmeras e microfones com o mesmo nome.
TEST(SettingsTest, NumeroRepetidoOuAbsurdoEDescartado) {
    const HostSettings settings = settingsFromJson(
        R"({"devices":{"ab":{"number":1},"cd":{"number":1},"ef":{"number":-3},"gh":{"number":900},
            "ij":{"number":3}}})");
    EXPECT_EQ(settings.devices.at("ab").number, 1);
    for (const char* id : {"cd", "ef", "gh"}) EXPECT_EQ(settings.devices.at(id).number, 0) << id;
    EXPECT_EQ(settings.devices.at("ij").number, 3);
}
