// Grava amostras válidas de cada formato, de onde o libFuzzer parte. Uso: make_seeds <diretório>
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <utility>

#include "md/agent/ipc.hpp"
#include "md/core/messages.hpp"
#include "md/core/mux.hpp"
#include "md/core/touch.hpp"
#include "md/host/settings.hpp"
#include "md/media/opus_codec.hpp"
#include "md/media/rtp.hpp"
#include "md/transport/pairing.hpp"
#include "md/transport/trust_store.hpp"
#include "records.hpp"

namespace fs = std::filesystem;
using namespace md;

namespace {

// Uma pasta de amostras por alvo, numeradas na ordem em que são criadas.
class Corpus {
  public:
    Corpus(const fs::path& root, const std::string& target) : folder_(root / target) {
        fs::create_directories(folder_);
    }
    void add(BytesView sample) {
        std::ofstream file(folder_ / ("amostra-" + std::to_string(next_++)), std::ios::binary);
        file.write(reinterpret_cast<const char*>(sample.data()),
                   static_cast<std::streamsize>(sample.size()));
    }

  private:
    fs::path folder_;
    int next_ = 0;
};

// Uma mensagem de cada tipo, inclusive dos que forem criados no futuro.
template <class Variant, std::size_t... Index>
void addEveryType(Corpus& corpus, std::index_sequence<Index...>) {
    (corpus.add(msg::encode(Variant(std::in_place_index<Index>))), ...);
}

void messages(const fs::path& root) {
    Corpus corpus(root, "fuzz_messages");
    addEveryType<msg::LinkMessage>(
        corpus, std::make_index_sequence<std::variant_size_v<msg::LinkMessage>>());
    addEveryType<msg::SessionMessage>(
        corpus, std::make_index_sequence<std::variant_size_v<msg::SessionMessage>>());
    msg::DeviceCapabilities device;
    device.panel = {2560, 1600};
    device.densityDpi = 320;
    device.maxTouches = 10;
    device.decoder = {{4096, 2160}, 60, true};
    device.encoder = {{1920, 1080}, 30, true};
    corpus.add(msg::encode(msg::SessionMessage(device)));
    corpus.add(msg::encode(msg::SessionMessage(msg::ScreenConfig{
        .generation = 1, .layout = 2, .display = {1920, 1200}, .video = {1920, 1200}, .fps = 60})));
    corpus.add(msg::encode(msg::SessionMessage(
        msg::CameraConfig{.epoch = 1, .video = {1280, 720}, .fps = 30, .rotationDegrees = 90})));
    msg::LinkHello nearby;
    nearby.displayName = "Tablet";
    nearby.intent = msg::Intent::Standby;
    corpus.add(msg::encode(msg::LinkMessage(nearby)));
}

// Um quadro H.264 com parâmetros e uma fatia grande o bastante para ocupar vários pacotes.
Message videoFrame(std::uint32_t generation, bool keyframe) {
    Message frame;
    frame.stream = StreamId::Screen;
    frame.generation = generation;
    frame.captureUs = 1'000'000;
    frame.keyframe = keyframe;
    if (keyframe) {
        frame.payload = {0, 0, 0, 1, 0x67, 0x42, 0xc0, 0x1f, 0, 0, 0, 1, 0x68, 0xce, 0x3c, 0x80};
    }
    const Bytes slice{0, 0, 0, 1, static_cast<std::uint8_t>(keyframe ? 0x65 : 0x41)};
    frame.payload.insert(frame.payload.end(), slice.begin(), slice.end());
    frame.payload.insert(frame.payload.end(), 3'000, 0x5a);
    return frame;
}

void cable(const fs::path& root) {
    Corpus corpus(root, "fuzz_mux");
    const SteadyClock clock;
    SendScheduler scheduler(clock);
    for (std::size_t stream = 0; stream < kStreamCount; ++stream) {
        Message message;
        message.stream = static_cast<StreamId>(stream);
        message.payload.assign(20, 0x11);
        (void)scheduler.enqueue(std::move(message));
    }
    (void)scheduler.enqueue(videoFrame(1, true));
    Bytes wire;
    while (scheduler.next(wire)) {
    }
    // O primeiro byte escolhe o tamanho dos pedaços em que o restante chega.
    for (const int step : {0, 26, 255}) {
        Bytes sample{static_cast<std::uint8_t>(step)};
        sample.insert(sample.end(), wire.begin(), wire.end());
        corpus.add(sample);
    }
}

void touch(const fs::path& root) {
    Corpus corpus(root, "fuzz_touch");
    TouchEncoder encoder;
    encoder.setLayout(1, Viewport({1000, 500}, {1000, 500}));
    Bytes sample;
    std::uint64_t at = 1'000;
    const auto step = [&](std::initializer_list<TouchSample> samples) {
        if (const auto frame = encoder.encode(samples, at += 8'000)) {
            fuzz::appendRecord(sample, 8'000, encodeTouch(*frame));
        }
    };
    step({{1, TouchPhase::Down, {100, 100}}});
    step({{1, TouchPhase::Move, {120, 110}}, {2, TouchPhase::Down, {300, 200}}});
    step({{1, TouchPhase::Up, {120, 110}}, {2, TouchPhase::Move, {310, 220}}});
    corpus.add(sample);
    fuzz::appendRecord(sample, 0, {});
    step({{2, TouchPhase::Cancel, {310, 220}}});
    corpus.add(sample);
}

void video(const fs::path& root) {
    Corpus corpus(root, "fuzz_rtp");
    rtp::Packetizer packetizer(96, 0x1234, 90'000);
    Bytes whole;
    Bytes withLoss;
    int index = 0;
    for (const bool keyframe : {true, false, true}) {
        for (const Bytes& packet : packetizer.packetizeVideo(videoFrame(1, keyframe))) {
            fuzz::appendRecord(whole, 500, packet);
            if (++index % 3 != 0) fuzz::appendRecord(withLoss, 9'000, packet);
        }
    }
    const std::array<std::uint16_t, 3> lost{2, 3, 40};
    fuzz::appendRecord(whole, 500, rtp::buildNack(1, 0x1234, lost));
    fuzz::appendRecord(whole, 500, rtp::buildPli(1, 0x1234));
    fuzz::appendRecord(whole, 500,
                       rtp::buildNote(1, msg::encode(msg::SessionMessage(msg::Ping{}))));
    corpus.add(whole);
    corpus.add(withLoss);
}

void audio(const fs::path& root) {
    Corpus corpus(root, "fuzz_audio");
    for (const AudioPurpose purpose : {AudioPurpose::Playback, AudioPurpose::Voice}) {
        OpusFrameEncoder encoder(purpose);
        Bytes sample;
        for (std::uint32_t block = 0; block < 12; ++block) {
            std::vector<float> tone(static_cast<std::size_t>(kFrameSamples * encoder.channels()));
            for (std::size_t i = 0; i < tone.size(); ++i) {
                tone[i] = 0.3F * std::sin(static_cast<float>(i) * 0.06F);
            }
            Bytes record;
            ByteWriter writer(record);
            writer.u32(block);
            writer.u64(block * 10'000ULL);
            writer.bytes(encoder.encode(tone));
            // Um bloco faltando faz o decodificador começar já pela recuperação de perdas.
            if (block != 5) fuzz::appendRecord(sample, 10'000, record);
        }
        corpus.add(sample);
    }
}

void texts(const fs::path& root) {
    Corpus corpus(root, "fuzz_text");
    const auto add = [&corpus](std::uint8_t kind, std::string_view text) {
        Bytes sample{kind};
        sample.insert(sample.end(), text.begin(), text.end());
        corpus.add(sample);
    };
    add(0, Invite{{"192.168.0.10", 47800}, Bytes(16, 7), Fingerprint{}}.toUri());
    add(1, "192.168.0.10:47800");
    add(1, "[fd00::1]:47800");
    add(2, "Telefone da sala \xe2\x80\xae \xf0\x9f\x93\xb1");
    HostSettings settings;
    settings.displayName = "PC";
    settings.networkInterface = "wlan0";
    settings.devices[std::string(64, 'a')] = {
        .profile = QualityProfile::Reading,
        .orientation = Orientation::Portrait,
        .placement = Placement{1.5, Spot{Side::Below, Align::Center, -8, "DP-1"}},
        .number = 2,
        .cable = "0011223344556677"};
    add(3, toJson(settings));
    TrustStore store("", [&add](const std::string& json) {
        add(4, json);
        return true;
    });
    (void)store.add(Fingerprint{}, "Telefone");
    store.decide(Fingerprint{}, Feature::Touch, [](Choice& choice) { choice = {true, true}; });
    add(5, ipc::frame(R"({"cmd":"state","id":1})") + ipc::frame("{}"));
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 2) {
        std::cerr << "uso: make_seeds <diretório>\n";
        return 2;
    }
    const fs::path root = argv[1];
    messages(root);
    cable(root);
    touch(root);
    video(root);
    audio(root);
    texts(root);
    return 0;
}
