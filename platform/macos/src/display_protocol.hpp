// Conversa entre o agente e o processo que segura uma tela virtual, por um soquete que só os dois têm.
#pragma once

#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <type_traits>

#include <unistd.h>

namespace md::holder {

// O programa que segura uma tela e, chamado com kChange, faz uma mudança nas telas e termina.
inline constexpr const char* kProgram = "multidisplay-display";
inline constexpr const char* kChange = "muda";

// Cria a tela ou muda a que o processo já segura.
struct Request {
    std::int32_t width = 0; // em pixels
    std::int32_t height = 0;
    double scale = 1.0;
};

struct Reply {
    std::uint32_t display = 0; // zero quando a tela não pôde ficar como pedido
    std::uint32_t count = 0;   // quantas de `scales` valem
    double scale = 1.0;        // a mais próxima da pedida
    std::array<double, 4> scales{};
};

template <class Message>
[[nodiscard]] bool send(int channel, const Message& message) {
    static_assert(std::is_trivially_copyable_v<Message>);
    return ::write(channel, &message, sizeof message) == static_cast<ssize_t>(sizeof message);
}

// Falso quando o outro lado saiu ou demorou mais do que o soquete espera.
template <class Message>
[[nodiscard]] bool receive(int channel, Message& message) {
    static_assert(std::is_trivially_copyable_v<Message>);
    auto* bytes = reinterpret_cast<char*>(&message);
    std::size_t received = 0;
    while (received < sizeof message) {
        const ssize_t part = ::read(channel, bytes + received, sizeof message - received);
        if (part < 0 && errno == EINTR) continue;
        if (part <= 0) return false;
        received += static_cast<std::size_t>(part);
    }
    return true;
}

} // namespace md::holder
