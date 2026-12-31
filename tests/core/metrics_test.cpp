// Medidas e a garantia de que o relatório exportado só tem campos técnicos.
#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include "md/core/metrics.hpp"

using namespace md;

TEST(Metrics, PercentisPeloPostoMaisProximo) {
    SampleWindow window(200);
    for (int i = 1; i <= 100; ++i) window.add(i);
    const Percentiles p = window.percentiles();
    EXPECT_DOUBLE_EQ(p.p50, 50);
    EXPECT_DOUBLE_EQ(p.p95, 95);
    EXPECT_DOUBLE_EQ(p.max, 100);
}

TEST(Metrics, JanelaEsqueceAmostrasAntigas) {
    SampleWindow window(10);
    for (int i = 0; i < 100; ++i) window.add(1000);
    for (int i = 0; i < 10; ++i) window.add(1);
    EXPECT_DOUBLE_EQ(window.percentiles().max, 1);
}

TEST(Metrics, TaxaPorSegundo) {
    RateMeter meter;
    Micros now{5'000'000};
    for (int i = 0; i < 120; ++i, now += Micros{16'667}) meter.add(now);
    EXPECT_NEAR(meter.perSecond(now), 60.0, 7.0);
    EXPECT_DOUBLE_EQ(meter.perSecond(now + Micros{3'000'000}), 0.0);
}

TEST(Metrics, ExportacaoSoContemCamposTecnicos) {
    SessionMetrics metrics;
    metrics.of(StreamId::Screen).latencyMs.add(12.345);
    MetricsContext context;
    context.version = "0.1.0";
    context.encoder = "openh264enc";
    const auto json = nlohmann::json::parse(exportMetrics(metrics, context, Micros{1'000'000}));
    EXPECT_EQ(json["streams"]["screen"]["latency_ms"]["samples"], 1);
    EXPECT_EQ(json["features"]["camera"], "unavailable");
    for (const char* key : {"name", "address", "token", "fingerprint", "window", "peer"}) {
        EXPECT_FALSE(json.contains(key)) << key;
    }
}
