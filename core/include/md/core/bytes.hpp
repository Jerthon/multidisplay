// Leitura e escrita binária em ordem de rede, sem cópias e sem acesso fora dos limites.
#pragma once

#include <cstdint>
#include <span>
#include <vector>

namespace md {

using Bytes = std::vector<std::uint8_t>;
using BytesView = std::span<const std::uint8_t>;

// Acrescenta valores ao fim de um buffer existente, que pode ser reutilizado entre mensagens.
class ByteWriter {
  public:
    explicit ByteWriter(Bytes& out) : out_(out) {}

    void u8(std::uint8_t value) { out_.push_back(value); }
    void u16(std::uint16_t value) { put(value, 2); }
    void u32(std::uint32_t value) { put(value, 4); }
    void u64(std::uint64_t value) { put(value, 8); }
    void bytes(BytesView data) { out_.insert(out_.end(), data.begin(), data.end()); }

  private:
    void put(std::uint64_t value, int size) {
        for (int shift = (size - 1) * 8; shift >= 0; shift -= 8) {
            out_.push_back(static_cast<std::uint8_t>(value >> shift));
        }
    }

    Bytes& out_;
};

// Lê dados não confiáveis. Uma leitura além do fim devolve zero e marca falha permanente, o que
// permite validar uma única vez, no final, com ok().
class ByteReader {
  public:
    explicit ByteReader(BytesView data) : data_(data) {}

    [[nodiscard]] std::uint8_t u8() { return static_cast<std::uint8_t>(get(1)); }
    [[nodiscard]] std::uint16_t u16() { return static_cast<std::uint16_t>(get(2)); }
    [[nodiscard]] std::uint32_t u32() { return static_cast<std::uint32_t>(get(4)); }
    [[nodiscard]] std::uint64_t u64() { return get(8); }

    [[nodiscard]] BytesView bytes(std::size_t size) {
        if (!take(size)) return {};
        return data_.subspan(position_ - size, size);
    }

    [[nodiscard]] std::size_t remaining() const { return failed_ ? 0 : data_.size() - position_; }
    [[nodiscard]] bool ok() const { return !failed_; }

  private:
    bool take(std::size_t size) {
        // Comparação pelo restante, e não pela soma, para não estourar com tamanhos hostis.
        if (failed_ || size > data_.size() - position_) {
            failed_ = true;
            return false;
        }
        position_ += size;
        return true;
    }

    std::uint64_t get(std::size_t size) {
        if (!take(size)) return 0;
        std::uint64_t value = 0;
        for (std::size_t i = position_ - size; i < position_; ++i) value = value << 8 | data_[i];
        return value;
    }

    BytesView data_;
    std::size_t position_ = 0;
    bool failed_ = false;
};

} // namespace md
