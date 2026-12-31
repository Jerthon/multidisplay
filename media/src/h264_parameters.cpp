// Reescrita do SPS, na sintaxe das seções 7.3.2.1.1 e E.1.1 da norma H.264. O que não muda é copiado
// bit a bit, para que os avisos do codificador que dependem dele continuem legíveis.
#include <cstdint>
#include <optional>

#include "md/media/h264.hpp"

namespace md::h264 {
namespace {

constexpr std::uint32_t kBaseline = 66;
constexpr std::uint32_t kMain = 77;
constexpr std::uint32_t kBt709 = 1;
constexpr std::uint32_t kUnspecifiedFormat = 5;
constexpr std::uint32_t kCustomAspect = 255;
constexpr std::uint32_t kLongestVector = 16; // em potência de dois: o maior alcance da norma
// A norma não admite mais do que isto; um valor maior só viria de dados corrompidos.
constexpr std::uint32_t kMaxSchedules = 32;
constexpr std::uint32_t kMaxCycle = 255;

// Lê bits de uma unidade NAL, saltando os bytes que só existem para ela não imitar um código de
// início.
class BitReader {
  public:
    explicit BitReader(BytesView nal) : data_(nal) {}

    std::uint32_t bit() {
        if (mask_ == 0 && !advance()) return 0;
        const bool set = (current_ & mask_) != 0;
        mask_ >>= 1U;
        return set ? 1 : 0;
    }
    std::uint32_t bits(unsigned count) {
        std::uint32_t value = 0;
        while (count-- > 0) value = (value << 1U) | bit();
        return value;
    }
    [[nodiscard]] bool good() const { return good_; }

  private:
    bool advance() {
        if (zeros_ >= 2 && next_ < data_.size() && data_[next_] == 3) {
            ++next_;
            zeros_ = 0;
        }
        if (next_ >= data_.size()) return good_ = false;
        current_ = data_[next_++];
        zeros_ = current_ == 0 ? zeros_ + 1 : 0;
        mask_ = 0x80;
        return true;
    }

    const BytesView data_;
    std::size_t next_ = 0;
    int zeros_ = 0;
    std::uint32_t current_ = 0;
    std::uint32_t mask_ = 0;
    bool good_ = true;
};

// Escreve bits e devolve a unidade NAL já protegida contra códigos de início.
class BitWriter {
  public:
    void bit(std::uint32_t value) {
        if (used_ == 0) bytes_.push_back(0);
        bytes_.back() |= static_cast<std::uint8_t>(value << (7U - used_));
        used_ = (used_ + 1) % 8;
    }
    void bits(std::uint32_t value, unsigned count) {
        while (count-- > 0) bit((value >> count) & 1U);
    }
    // Número de tamanho variável (Exp-Golomb).
    void number(std::uint32_t value) {
        unsigned length = 0;
        while (((value + 1) >> (length + 1)) != 0) ++length;
        bits(0, length);
        bits(value + 1, length + 1);
    }
    [[nodiscard]] Bytes finish() {
        bit(1);
        Bytes nal;
        nal.reserve(bytes_.size() + 4);
        int zeros = 0;
        for (const std::uint8_t byte : bytes_) {
            if (zeros == 2 && byte <= 3) {
                nal.push_back(3);
                zeros = 0;
            }
            nal.push_back(byte);
            zeros = byte == 0 ? zeros + 1 : 0;
        }
        return nal;
    }

  private:
    Bytes bytes_;
    unsigned used_ = 0;
};

// Copia o SPS enquanto o interpreta.
class Transcript {
  public:
    explicit Transcript(BytesView nal) : in_(nal) {}

    [[nodiscard]] std::optional<Bytes> run() {
        copy(8);
        const std::uint32_t profile = copy(8);
        if (profile != kBaseline && profile != kMain) return std::nullopt;
        copy(16);     // restrições e nível
        copyNumber(); // identificador
        copyNumber(); // tamanho do contador de quadros
        copyPictureOrder();
        const std::uint32_t references = copyNumber();
        copy(1);
        copyNumber(); // largura
        copyNumber(); // altura
        if (copy(1) == 0) copy(1);
        copy(1);
        if (copy(1) != 0) copyNumbers(4); // margens cortadas
        extended_ = in_.bit() != 0;
        out_.bit(1);
        copyUsability(references);
        if (!in_.good() || !valid_) return std::nullopt;
        return out_.finish();
    }

  private:
    std::uint32_t copy(unsigned count) {
        const std::uint32_t value = in_.bits(count);
        out_.bits(value, count);
        return value;
    }
    // Com sinal ou sem ele, o número ocupa os mesmos bits.
    std::uint32_t copyNumber() {
        unsigned zeros = 0;
        while (in_.good() && copy(1) == 0) {
            if (++zeros == 32) return invalid();
        }
        return (1U << zeros) - 1 + copy(zeros);
    }
    void copyNumbers(int count) {
        while (count-- > 0) copyNumber();
    }
    std::uint32_t invalid() {
        valid_ = false;
        return 0;
    }

    void copyPictureOrder() {
        const std::uint32_t type = copyNumber();
        if (type == 0) copyNumber();
        if (type != 1) return;
        copy(1);
        copyNumbers(2);
        const std::uint32_t cycle = copyNumber();
        if (cycle > kMaxCycle) {
            invalid();
            return;
        }
        copyNumbers(static_cast<int>(cycle));
    }

    // O bloco final só existe em parte dos vídeos. Sem ele, nada nele foi declarado.
    bool declared() { return extended_ && in_.bit() != 0; }
    bool copyDeclared() {
        const bool value = declared();
        out_.bit(value ? 1 : 0);
        return value;
    }
    void copyUsability(std::uint32_t references) {
        if (copyDeclared() && copy(8) == kCustomAspect) copy(32);
        if (copyDeclared()) copy(1); // área visível
        writeColor();
        if (copyDeclared()) copyNumbers(2); // posição das cores
        if (copyDeclared()) {               // relógio
            copy(32);
            copy(32);
            copy(1);
        }
        const bool units = copyDeclared();
        if (units) copySchedules();
        const bool slices = copyDeclared();
        if (slices) copySchedules();
        if (units || slices) copy(1);
        copyDeclared(); // horário de cada quadro
        // O que o codificador diz sobre a ordem dos quadros vem no fim e fica para trás.
        out_.bit(1);
        out_.bit(1);                 // vetores além da borda
        out_.number(0);              // sem limite de bytes por quadro
        out_.number(0);              // nem por bloco
        out_.number(kLongestVector); // na horizontal
        out_.number(kLongestVector); // e na vertical
        out_.number(0);              // nenhum quadro fora de ordem
        out_.number(references);
    }
    void writeColor() {
        std::uint32_t format = kUnspecifiedFormat;
        if (declared()) {
            format = in_.bits(3);
            in_.bit();
            if (in_.bit() != 0) in_.bits(24);
        }
        out_.bit(1);
        out_.bits(format, 3);
        out_.bit(0); // níveis de 16 a 235
        out_.bit(1);
        out_.bits(kBt709, 8);
        out_.bits(kBt709, 8);
        out_.bits(kBt709, 8);
    }
    // Parâmetros da taxa, de que dependem os avisos de tempo do codificador.
    void copySchedules() {
        const std::uint32_t others = copyNumber();
        if (others >= kMaxSchedules) {
            invalid();
            return;
        }
        copy(8);
        for (std::uint32_t schedule = 0; schedule <= others; ++schedule) {
            copyNumbers(2);
            copy(1);
        }
        copy(20);
    }

    BitReader in_;
    BitWriter out_;
    bool extended_ = false;
    bool valid_ = true;
};

} // namespace

void completeParameters(Bytes& accessUnit) {
    Bytes result;
    bool changed = false;
    forEachNal(accessUnit, [&](BytesView nal) {
        if (nalType(nal[0]) == kSps) {
            if (const auto complete = Transcript(nal).run()) {
                appendNal(result, *complete);
                changed = true;
                return;
            }
        }
        appendNal(result, nal);
    });
    if (changed) accessUnit = std::move(result);
}

} // namespace md::h264
