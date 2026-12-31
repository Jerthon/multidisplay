// Reconhecimento do celular, troca para o modo acessório e canal do cabo, contra um aparelho USB
// simulado.
#include <deque>
#include <fstream>
#include <regex>
#include <set>
#include <string>

#include <gtest/gtest.h>

#include "md/usb/accessory.hpp"

using namespace md;

namespace {

struct Log {
    int protocol = 2;
    std::vector<std::string> strings;
    bool started = false;
    std::vector<std::size_t> writes;
    Bytes written;
    std::deque<Bytes> incoming;
    int partial = 0;      // aceita só parte da próxima escrita
    bool ignored = false; // ninguém lê do outro lado
    bool unplugged = false;
};

// Aparelho simulado: registra os pedidos e entrega pacotes combinados pelo teste.
class FakePort final : public UsbPort {
  public:
    explicit FakePort(Log& log) : log_(log) {}
    int controlIn(std::uint8_t request, std::span<std::uint8_t> data) override {
        if (log_.unplugged) return kGone;
        if (request != 51 || log_.protocol < 0) return kRefused;
        data[0] = static_cast<std::uint8_t>(log_.protocol);
        data[1] = 0;
        return 2;
    }
    int controlOut(std::uint8_t request, std::uint16_t index, BytesView data) override {
        if (request == 52) {
            EXPECT_EQ(index, log_.strings.size());
            EXPECT_EQ(data.back(), 0);
            log_.strings.emplace_back(data.begin(), data.end() - 1);
        }
        log_.started = log_.started || request == 53;
        return static_cast<int>(data.size());
    }
    int bulkIn(std::span<std::uint8_t> data, Millis) override {
        if (log_.unplugged) return kGone;
        if (log_.incoming.empty()) return kTimeout;
        const Bytes packet = log_.incoming.front();
        log_.incoming.pop_front();
        std::copy(packet.begin(), packet.end(), data.begin());
        return static_cast<int>(packet.size());
    }
    int bulkOut(BytesView data, Millis) override {
        if (log_.unplugged) return kGone;
        if (log_.ignored) return kTimeout;
        std::size_t size = data.size();
        if (log_.partial > 0) size = static_cast<std::size_t>(std::exchange(log_.partial, 0));
        log_.writes.push_back(size);
        log_.written.insert(log_.written.end(), data.begin(),
                            data.begin() + static_cast<std::ptrdiff_t>(size));
        return static_cast<int>(size);
    }
    std::size_t maxPacket() const override { return 512; }

  private:
    Log& log_;
};

Bytes sequence(std::size_t size) {
    Bytes data(size);
    for (std::size_t i = 0; i < size; ++i) data[i] = static_cast<std::uint8_t>(i * 7);
    return data;
}

// Todos os grupos capturados em um texto, como números hexadecimais.
std::set<int> captures(const std::string& text, const std::regex& pattern) {
    std::set<int> values;
    for (std::sregex_iterator i(text.begin(), text.end(), pattern), end; i != end; ++i) {
        values.insert(std::stoi((*i)[1], nullptr, 16));
    }
    return values;
}

} // namespace

TEST(PhoneEvidenceTest, CelularVemAntesDeAdaptadorDaMesmaMarca) {
    constexpr std::uint16_t kGoogle = 0x18d1;
    constexpr std::uint16_t kMediaTek = 0x0e8d;
    constexpr std::uint16_t kUnknown = 0x1234;
    constexpr UsbFace kFiles{0x06, 0x01, 0x01};
    constexpr UsbFace kDebugging{0xff, 0x42, 0x01};
    constexpr UsbFace kOwn{0xff, 0xff, 0xff};
    constexpr UsbFace kDisk{0x08, 0x06, 0x50};
    const auto evidence = [](std::uint16_t vendor, std::vector<UsbFace> faces) {
        return phoneEvidence(vendor, faces);
    };
    EXPECT_EQ(evidence(kGoogle, {kFiles}), PhoneEvidence::Certain);
    EXPECT_EQ(evidence(kUnknown, {kFiles}), PhoneEvidence::Certain);
    EXPECT_EQ(evidence(kUnknown, {kDisk, kDebugging}), PhoneEvidence::Certain);
    EXPECT_EQ(evidence(kMediaTek, {kOwn}), PhoneEvidence::Maker);
    EXPECT_LT(PhoneEvidence::Maker, PhoneEvidence::Certain);
    EXPECT_EQ(evidence(kMediaTek, {kOwn, kDisk}), PhoneEvidence::None);
    EXPECT_EQ(evidence(kUnknown, {kOwn}), PhoneEvidence::None);
    EXPECT_EQ(evidence(kGoogle, {}), PhoneEvidence::None);
}

// Um aparelho que só o programa reconhece apareceria como acesso negado; um que só a regra
// reconhece ficaria aberto sem motivo.
TEST(PhoneEvidenceTest, ProgramaERegraDoSistemaConcordam) {
    std::ifstream file(MD_UDEV_RULE);
#ifdef _WIN32
    // Num Windows de verdade, os testes chegam prontos, sem os arquivos do projeto.
    if (!file) GTEST_SKIP() << "sem a regra do Linux";
#endif
    std::set<int> makers;
    std::set<int> others;
    for (std::string line; std::getline(file, line);) {
        const bool grants = line.find("uaccess") != std::string::npos;
        if (line.starts_with("ATTR{idVendor}") && line.find("idProduct") == std::string::npos) {
            makers.merge(captures(line, std::regex(R"(["|]([0-9a-f]{4})(?=["|]))")));
        } else if (line.starts_with("ENV{ID_USB_INTERFACES}") && !grants) {
            others.merge(captures(line, std::regex(R"(\*:([0-9a-f]{2})\*)")));
        }
    }
    std::set<int> knownMakers;
    for (int vendor = 0; vendor <= 0xffff; ++vendor) {
        const std::array faces{UsbFace{0xff, 0xff, 0x00}};
        if (phoneEvidence(static_cast<std::uint16_t>(vendor), faces) != PhoneEvidence::None) {
            knownMakers.insert(vendor);
        }
    }
    std::set<int> knownOthers;
    for (int kind = 0; kind <= 0xff; ++kind) {
        const std::array faces{UsbFace{static_cast<std::uint8_t>(kind), 0xff, 0x00}};
        if (phoneEvidence(0x18d1, faces) == PhoneEvidence::None) knownOthers.insert(kind);
    }
    EXPECT_FALSE(makers.empty());
    EXPECT_EQ(knownMakers, makers);
    EXPECT_EQ(knownOthers, others);
}

TEST(AccessoryTest, ApresentaSeEPedeOModo) {
    Log log;
    FakePort port(log);
    EXPECT_EQ(requestAccessory(port), SwitchResult::Switched);
    ASSERT_EQ(log.strings.size(), 6U);
    EXPECT_EQ(log.strings[0], "MultiDisplay");
    EXPECT_EQ(log.strings[1], "MultiDisplay Host");
    EXPECT_TRUE(log.started);
}

TEST(AccessoryTest, AparelhoSemSuporteNaoRecebePedidos) {
    for (const int protocol : {-1, 0}) {
        Log log;
        log.protocol = protocol;
        FakePort port(log);
        EXPECT_EQ(requestAccessory(port), SwitchResult::Unsupported);
        EXPECT_TRUE(log.strings.empty());
        EXPECT_FALSE(log.started);
    }
}

TEST(AccessoryTest, CaboSoltoNaoEFaltaDeSuporte) {
    Log log;
    log.unplugged = true;
    FakePort port(log);
    EXPECT_EQ(requestAccessory(port), SwitchResult::Failed);
}

TEST(UsbChannelTest, NenhumaEscritaTerminaEmPacoteCheio) {
    for (const std::size_t size :
         {1UL, 511UL, 512UL, 513UL, 1'024UL, 16'384UL, 40'000UL, 65'536UL}) {
        Log log;
        UsbChannel channel(std::make_unique<FakePort>(log));
        const Bytes data = sequence(size);
        ASSERT_TRUE(channel.write(data));
        EXPECT_EQ(log.written, data);
        for (const std::size_t part : log.writes) {
            EXPECT_NE(part % 512, 0U) << size;
            EXPECT_LE(part, UsbChannel::kTransfer);
        }
    }
}

TEST(UsbChannelTest, EscritaParcialContinuaDeOndeParou) {
    Log log;
    log.partial = 1'024;
    UsbChannel channel(std::make_unique<FakePort>(log));
    const Bytes data = sequence(5'000);
    ASSERT_TRUE(channel.write(data));
    EXPECT_EQ(log.written, data);
}

TEST(UsbChannelTest, LeituraPreservaSobrasEPrazo) {
    Log log;
    log.incoming = {sequence(100)};
    UsbChannel channel(std::make_unique<FakePort>(log));
    EXPECT_TRUE(channel.waitData(Micros{0}));
    Bytes out(60);
    EXPECT_EQ(channel.read(out), 60U);
    EXPECT_EQ(channel.read(out), 40U);
    EXPECT_EQ(out[0], static_cast<std::uint8_t>(60 * 7));
    channel.setReadDeadline(SteadyClock::instance().now());
    EXPECT_EQ(channel.read(out), 0U);
    EXPECT_FALSE(channel.closed());
}

TEST(UsbChannelTest, CaboRetiradoEncerraOsDoisSentidos) {
    Log log;
    UsbChannel channel(std::make_unique<FakePort>(log));
    log.unplugged = true;
    Bytes out(10);
    EXPECT_EQ(channel.read(out), 0U);
    EXPECT_TRUE(channel.closed());
    EXPECT_TRUE(channel.lost());
    EXPECT_FALSE(channel.write(out));
}

// O aplicativo pode ser fechado logo depois de mandar o primeiro pacote. O computador ficaria preso
// na resposta, e com ele o cabo.
TEST(UsbChannelTest, EscritaDesisteQuandoNinguemLe) {
    Log log;
    log.ignored = true;
    UsbChannel channel(std::make_unique<FakePort>(log), Millis{50});
    EXPECT_FALSE(channel.write(sequence(10)));
    EXPECT_TRUE(channel.closed());
    EXPECT_TRUE(channel.lost());
}
