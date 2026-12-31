// Registro técnico do processo. Mensagens nunca devem conter endereços, nomes de pessoas ou de
// janelas, códigos de pareamento, chaves nem conteúdo de mídia (seção 9 do PRD).
#pragma once

#include <format>
#include <functional>
#include <string>
#include <string_view>
#include <utility>

namespace md::log {

enum class Level : int { Debug, Info, Warn, Error };

// Destino das mensagens: stderr no computador, logcat no Android.
using Sink = std::function<void(Level, std::string_view component, std::string_view message)>;

void setSink(Sink sink);
void setLevel(Level level);
[[nodiscard]] bool enabled(Level level);
void write(Level level, std::string_view component, std::string_view message);

template <class... Args>
void print(Level level, std::string_view component, std::format_string<Args...> format,
           Args&&... args) {
    // Formata só quando a mensagem será emitida: o custo em produção é uma comparação.
    if (enabled(level)) {
        write(level, component, std::format(format, std::forward<Args>(args)...));
    }
}

template <class... Args>
void debug(std::string_view component, std::format_string<Args...> format, Args&&... args) {
    print(Level::Debug, component, format, std::forward<Args>(args)...);
}
template <class... Args>
void info(std::string_view component, std::format_string<Args...> format, Args&&... args) {
    print(Level::Info, component, format, std::forward<Args>(args)...);
}
template <class... Args>
void warn(std::string_view component, std::format_string<Args...> format, Args&&... args) {
    print(Level::Warn, component, format, std::forward<Args>(args)...);
}
template <class... Args>
void error(std::string_view component, std::format_string<Args...> format, Args&&... args) {
    print(Level::Error, component, format, std::forward<Args>(args)...);
}

} // namespace md::log
