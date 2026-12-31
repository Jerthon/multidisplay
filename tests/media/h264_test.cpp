// Leitura das unidades H.264 que o transporte precisa reconhecer, e dos parâmetros completados.
#include <array>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "md/core/quality.hpp"
#include "md/core/viewport.hpp"
#include "md/media/h264.hpp"

using namespace md;

namespace {

// Um SPS como texto de zeros e uns: monta e lê os campos sem usar o código em teste.
class Bits {
  public:
    Bits() = default;
    explicit Bits(BytesView nal) {
        int zeros = 0;
        for (const std::uint8_t byte : nal) {
            if (zeros >= 2 && byte == 3) {
                zeros = 0;
                continue;
            }
            zeros = byte == 0 ? zeros + 1 : 0;
            put(byte, 8);
        }
    }
    void put(std::uint32_t value, int count) {
        while (count-- > 0) text_ += (value >> count) & 1U ? '1' : '0';
    }
    void number(std::uint32_t value) {
        int length = 0;
        while ((value + 1) >> (length + 1) != 0) ++length;
        put(0, length);
        put(value + 1, length + 1);
    }
    [[nodiscard]] std::uint32_t take(int count) {
        std::uint32_t value = 0;
        while (count-- > 0) value = value * 2 + (text_.at(next_++) == '1' ? 1 : 0);
        return value;
    }
    [[nodiscard]] std::uint32_t takeNumber() {
        int zeros = 0;
        while (take(1) == 0) ++zeros;
        return (1U << zeros) - 1 + take(zeros);
    }
    // Só a marca de fim e o preenchimento restam.
    [[nodiscard]] bool finished() const {
        return text_.find('1', next_) == next_ && text_.find('1', next_ + 1) == std::string::npos &&
               text_.size() - next_ <= 8;
    }
    [[nodiscard]] Bytes nal() const {
        std::string padded = text_ + '1';
        padded.resize((padded.size() + 7) / 8 * 8, '0');
        Bytes result;
        int zeros = 0;
        for (std::size_t index = 0; index < padded.size(); index += 8) {
            const auto byte =
                static_cast<std::uint8_t>(std::stoi(padded.substr(index, 8), nullptr, 2));
            if (zeros == 2 && byte <= 3) {
                result.push_back(3);
                zeros = 0;
            }
            result.push_back(byte);
            zeros = byte == 0 ? zeros + 1 : 0;
        }
        return result;
    }

  private:
    std::string text_;
    std::size_t next_ = 0;
};

// 1280x800 no perfil pedido, até o bloco opcional do fim.
Bits parameters(std::uint32_t profile, std::uint32_t references) {
    Bits bits;
    bits.put(0x67, 8);
    bits.put(profile, 8);
    bits.put(0xC0, 8);
    bits.put(32, 8);
    for (const std::uint32_t value : {0U, 4U, 2U, references}) bits.number(value);
    bits.put(0, 1);
    bits.number(79);
    bits.number(49);
    bits.put(0b110, 3); // quadros inteiros, sem margens cortadas
    return bits;
}

Bytes unit(const Bits& sps) {
    Bytes data;
    h264::appendNal(data, sps.nal());
    h264::appendNal(data, Bytes{0x68, 0xCE, 0x3C, 0x80});
    h264::appendNal(data, Bytes{0x65, 0x88, 0x84, 0x21});
    return data;
}

std::vector<Bytes> units(BytesView data) {
    std::vector<Bytes> result;
    h264::forEachNal(data, [&](BytesView nal) { result.emplace_back(nal.begin(), nal.end()); });
    return result;
}

// Confere o começo, que não muda, e para no bloco do fim.
void skipParameters(Bits& bits, std::uint32_t references) {
    EXPECT_EQ(bits.take(8), 0x67U);
    EXPECT_EQ(bits.take(8), 66U);
    EXPECT_EQ(bits.take(16), 0xC020U);
    for (const std::uint32_t value : {0U, 4U, 2U, references}) EXPECT_EQ(bits.takeNumber(), value);
    EXPECT_EQ(bits.take(1), 0U);
    EXPECT_EQ(bits.takeNumber(), 79U);
    EXPECT_EQ(bits.takeNumber(), 49U);
    EXPECT_EQ(bits.take(3), 0b110U);
    EXPECT_EQ(bits.take(1), 1U);
}

void expectColor(Bits& bits, std::uint32_t format) {
    EXPECT_EQ(bits.take(1), 1U);
    EXPECT_EQ(bits.take(3), format);
    EXPECT_EQ(bits.take(1), 0U); // níveis limitados
    EXPECT_EQ(bits.take(1), 1U);
    EXPECT_EQ(bits.take(24), 0x010101U); // BT.709
}

void expectOrder(Bits& bits, std::uint32_t references) {
    EXPECT_EQ(bits.take(1), 1U);
    EXPECT_EQ(bits.take(1), 1U);
    for (const std::uint32_t value : {0U, 0U, 16U, 16U, 0U, references}) {
        EXPECT_EQ(bits.takeNumber(), value);
    }
    EXPECT_TRUE(bits.finished());
}

} // namespace

TEST(H264, SeparaUnidadesComCodigosDeTresEQuatroBytes) {
    const Bytes data{0, 0, 0, 1, 0x67, 1, 2, 0, 0, 1, 0x68, 3, 0, 0, 0, 1, 0x65, 4, 5, 6};
    std::vector<std::size_t> sizes;
    std::vector<int> types;
    h264::forEachNal(data, [&](BytesView nal) {
        sizes.push_back(nal.size());
        types.push_back(h264::nalType(nal[0]));
    });
    EXPECT_EQ(types, (std::vector<int>{7, 8, 5}));
    EXPECT_EQ(sizes, (std::vector<std::size_t>{3, 2, 4}));
    EXPECT_TRUE(h264::isKeyframe(data));
    EXPECT_TRUE(h264::startsSequence(data));
}

TEST(H264, IdrSemParametrosNaoIniciaUmDecodificador) {
    const Bytes idr{0, 0, 1, 0x65, 1, 2};
    EXPECT_TRUE(h264::isKeyframe(idr));
    EXPECT_FALSE(h264::startsSequence(idr));
}

TEST(H264, SuportaDadosVaziosETruncados) {
    int count = 0;
    const auto visit = [&](BytesView) { ++count; };
    h264::forEachNal({}, visit);
    h264::forEachNal(Bytes{0, 0}, visit);
    h264::forEachNal(Bytes{0, 0, 1}, visit);
    h264::forEachNal(Bytes{1, 1, 1, 1}, visit);
    EXPECT_EQ(count, 0);
    h264::forEachNal(Bytes{0, 0, 1, 9}, visit);
    EXPECT_EQ(count, 1);
}

// Valores da tabela A-1 da norma, com os 20% dos cabeçalhos.
TEST(H264, TaxaDoNivelAcompanhaAImagem) {
    EXPECT_EQ(h264::levelBitrate({640, 360}, 30), 12'000'000U);
    EXPECT_EQ(h264::levelBitrate({960, 600}, 30), 16'800'000U);
    EXPECT_EQ(h264::levelBitrate({1280, 800}, 53), 24'000'000U);
    EXPECT_EQ(h264::levelBitrate({1920, 1080}, 60), 60'000'000U);
    EXPECT_EQ(h264::levelBitrate({2560, 1600}, 60), 288'000'000U);
}

// O OpenH264 ignora uma taxa acima do nível da imagem, e a adaptação deixaria de funcionar.
TEST(H264, NenhumaTaxaDaEscadaPassaDoNivel) {
    for (const Size display : {Size{1280, 720}, Size{1280, 800}, Size{1920, 1080}, Size{1920, 1200},
                               Size{2000, 1200}, Size{2560, 1600}, Size{2960, 1848}}) {
        for (const int panelHz : {30, 53, 60, 120}) {
            for (int profile = 0; profile < 3; ++profile) {
                const auto levels = screenLevels(static_cast<QualityProfile>(profile), panelHz);
                const double reference =
                    referenceBitrate(display, levels.front().fps, RouteKind::Usb);
                for (const VideoLevel& level : levels) {
                    const Size video = scaledVideoSize(display, level.scale);
                    EXPECT_LT(reference * level.maxRate, h264::levelBitrate(video, level.fps))
                        << video.width << 'x' << video.height << " a " << level.fps;
                }
            }
        }
    }
}

// ---- Parâmetros completados ----

TEST(H264, ParametrosSemDescricaoGanhamCorEOrdem) {
    Bits sps = parameters(66, 2);
    sps.put(0, 1);
    Bytes data = unit(sps);
    const std::vector<Bytes> before = units(data);
    h264::completeParameters(data);
    const std::vector<Bytes> after = units(data);
    ASSERT_EQ(after.size(), 3U);
    EXPECT_EQ(after[1], before[1]);
    EXPECT_EQ(after[2], before[2]);
    Bits complete(after[0]);
    skipParameters(complete, 2);
    EXPECT_EQ(complete.take(2), 0U);
    expectColor(complete, 5);
    EXPECT_EQ(complete.take(5), 0U);
    expectOrder(complete, 2);

    // Uma segunda passagem não muda mais nada.
    const Bytes once = data;
    h264::completeParameters(data);
    EXPECT_EQ(data, once);
}

// Os avisos de tempo do codificador só podem ser lidos com o que ele declarou sobre a taxa.
TEST(H264, ParametrosMantemORestoDaDescricao) {
    Bits sps = parameters(66, 1);
    sps.put(1, 1);
    sps.put(1, 1);
    sps.put(255, 8);
    sps.put(0x00010001, 32); // ponto quadrado, com zeros que pedem proteção
    sps.put(0b11, 2);
    sps.put(1, 1); // cores de definição padrão, com todos os níveis
    sps.put(2, 3);
    sps.put(0b11, 2);
    sps.put(0x060606, 24);
    sps.put(1, 1);
    sps.number(1);
    sps.number(1);
    sps.put(1, 1);
    sps.put(1, 32);
    sps.put(120, 32);
    sps.put(1, 1);
    for (int block = 0; block < 2; ++block) {
        sps.put(1, 1);
        sps.number(1);
        sps.put(0x12, 8);
        for (int schedule = 0; schedule < 2; ++schedule) {
            sps.number(9'999);
            sps.number(77);
            sps.put(1, 1);
        }
        sps.put(0xABCDE, 20);
    }
    sps.put(0, 1);
    sps.put(1, 1);
    sps.put(1, 1); // até dois quadros fora de ordem
    sps.put(1, 1);
    for (const std::uint32_t value : {2U, 1U, 9U, 9U, 2U, 4U}) sps.number(value);
    Bytes data = unit(sps);
    h264::completeParameters(data);
    Bits complete(units(data)[0]);
    skipParameters(complete, 1);
    EXPECT_EQ(complete.take(1), 1U);
    EXPECT_EQ(complete.take(8), 255U);
    EXPECT_EQ(complete.take(32), 0x00010001U);
    EXPECT_EQ(complete.take(2), 0b11U);
    expectColor(complete, 2);
    EXPECT_EQ(complete.take(1), 1U);
    EXPECT_EQ(complete.takeNumber(), 1U);
    EXPECT_EQ(complete.takeNumber(), 1U);
    EXPECT_EQ(complete.take(1), 1U);
    EXPECT_EQ(complete.take(32), 1U);
    EXPECT_EQ(complete.take(32), 120U);
    EXPECT_EQ(complete.take(1), 1U);
    for (int block = 0; block < 2; ++block) {
        EXPECT_EQ(complete.take(1), 1U);
        EXPECT_EQ(complete.takeNumber(), 1U);
        EXPECT_EQ(complete.take(8), 0x12U);
        for (int schedule = 0; schedule < 2; ++schedule) {
            EXPECT_EQ(complete.takeNumber(), 9'999U);
            EXPECT_EQ(complete.takeNumber(), 77U);
            EXPECT_EQ(complete.take(1), 1U);
        }
        EXPECT_EQ(complete.take(20), 0xABCDEU);
    }
    EXPECT_EQ(complete.take(2), 0b01U);
    expectOrder(complete, 1);
}

TEST(H264, ParametrosQueNaoSeEntendeFicamComoVieram) {
    Bits high = parameters(100, 1);
    high.put(0, 1);
    Bytes data = unit(high);
    const Bytes original = data;
    h264::completeParameters(data);
    EXPECT_EQ(data, original);

    // Cortados em qualquer ponto, também.
    Bits sps = parameters(66, 1);
    sps.put(0, 1);
    const Bytes whole = sps.nal();
    for (std::size_t size = 1; size + 1 < whole.size(); ++size) {
        Bytes cut;
        h264::appendNal(cut, BytesView(whole).first(size));
        const Bytes before = cut;
        h264::completeParameters(cut);
        EXPECT_EQ(cut, before) << size;
    }
    Bytes nothing;
    h264::completeParameters(nothing);
    EXPECT_TRUE(nothing.empty());
}
