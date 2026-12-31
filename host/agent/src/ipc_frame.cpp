// O formato das mensagens do canal local, igual em todos os sistemas.
#include "md/agent/ipc.hpp"

namespace md::ipc {
namespace {

constexpr std::size_t kHeader = 4;

} // namespace

std::string frame(std::string_view message) {
    std::string out;
    out.reserve(kHeader + message.size());
    for (unsigned shift = 0; shift < 32; shift += 8) {
        out.push_back(static_cast<char>((message.size() >> shift) & 0xff));
    }
    return out.append(message);
}

// Um tamanho acima do limite encerra a conexão antes de qualquer reserva de memória.
std::optional<std::string> unframe(std::string& buffer, bool& valid) {
    if (buffer.size() < kHeader) return std::nullopt;
    std::size_t size = 0;
    for (std::size_t i = 0; i < kHeader; ++i) {
        size |= static_cast<std::size_t>(static_cast<unsigned char>(buffer[i])) << (8 * i);
    }
    if (size > kMaxMessage) {
        valid = false;
        return std::nullopt;
    }
    if (buffer.size() < kHeader + size) return std::nullopt;
    std::string message = buffer.substr(kHeader, size);
    buffer.erase(0, kHeader + size);
    return message;
}

} // namespace md::ipc
