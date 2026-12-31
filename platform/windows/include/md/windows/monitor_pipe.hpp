// Conversa entre o agente, que tem só os direitos da pessoa, e o serviço que cria as telas, o que o
// Windows reserva a quem tem privilégios. Uma conexão vale uma tela: quando ela termina, mesmo por uma
// queda do agente, a tela some.
#pragma once

#include <cstdint>

#include <windows.h>

namespace md::win {

inline constexpr const wchar_t* kMonitorPipe = LR"(\\.\pipe\MultiDisplay.tela)";
inline constexpr const wchar_t* kMonitorService = L"MultiDisplayTela";
// Ler, escrever e ajustar o modo de leitura, mas não criar outra instância do pipe: com ela, um programa
// poderia atender no lugar do serviço.
inline constexpr DWORD kMonitorAccess = FILE_GENERIC_READ | FILE_WRITE_DATA | FILE_WRITE_ATTRIBUTES;

// O maior número de aparelho que o agente distribui.
inline constexpr std::uint32_t kLastMonitor = 64;
// Nenhum aparelho pede menos nem mais do que isto.
inline constexpr std::uint32_t kShortestSide = 320;
inline constexpr std::uint32_t kLongestSide = 4096;

inline constexpr std::uint32_t kMonitorVersion = 1;

// Cria a tela ou muda o tamanho da que esta conexão já tem.
struct MonitorRequest {
    std::uint32_t version = kMonitorVersion;
    std::uint32_t number = 0; // do aparelho
    std::uint32_t width = 0;
    std::uint32_t height = 0;
};

enum class MonitorStatus : std::uint32_t {
    Ok,
    Invalid,
    Taken,         // outra conta deste computador usa a tela deste número
    DriverMissing, // o Windows não tem o driver da tela virtual
    DriverTaken,   // outro programa usa o mesmo driver com os próprios ajustes
    Failed,
};

struct MonitorReply {
    std::uint32_t version = kMonitorVersion;
    MonitorStatus status = MonitorStatus::Failed;
};

} // namespace md::win
