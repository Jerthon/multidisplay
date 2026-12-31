// O mínimo do Win32 que todo o código do Windows usa: posse de identificadores, texto e permissões.
#pragma once

#include <array>
#include <string>
#include <string_view>
#include <utility>

#include <windows.h>

namespace md::win {

// Identificador do sistema com posse única.
class Handle {
  public:
    Handle() = default;
    // As funções do Windows usam nulo ou INVALID_HANDLE_VALUE para dizer que falharam.
    explicit Handle(HANDLE handle) : handle_(handle == INVALID_HANDLE_VALUE ? nullptr : handle) {}
    ~Handle() { reset(); }
    Handle(Handle&& other) noexcept : handle_(std::exchange(other.handle_, nullptr)) {}
    Handle& operator=(Handle&& other) noexcept {
        if (this != &other) {
            reset();
            handle_ = std::exchange(other.handle_, nullptr);
        }
        return *this;
    }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;

    [[nodiscard]] HANDLE get() const { return handle_; }
    [[nodiscard]] explicit operator bool() const { return handle_ != nullptr; }
    void reset() {
        if (handle_ != nullptr) ::CloseHandle(std::exchange(handle_, nullptr));
    }

  private:
    HANDLE handle_ = nullptr;
};

// Evento que fica aceso até reset().
[[nodiscard]] inline Handle newEvent() {
    return Handle(::CreateEventW(nullptr, TRUE, FALSE, nullptr));
}

// Conclui uma operação começada por `start` em um arquivo aberto com FILE_FLAG_OVERLAPPED. Falso quando
// ela falha, passa do prazo ou é interrompida pelo evento, que pode ser nulo.
template <class Start>
[[nodiscard]] bool complete(HANDLE file, HANDLE interrupt, DWORD limitMs, DWORD& size,
                            Start&& start) {
    const Handle done = newEvent();
    OVERLAPPED operation{};
    operation.hEvent = done.get();
    if (std::forward<Start>(start)(operation) == 0 && ::GetLastError() != ERROR_IO_PENDING) {
        return false;
    }
    const std::array<HANDLE, 2> events{done.get(), interrupt};
    if (::WaitForMultipleObjects(interrupt != nullptr ? 2 : 1, events.data(), FALSE, limitMs) !=
        WAIT_OBJECT_0) {
        ::CancelIoEx(file, &operation);
    }
    // Mesmo cancelada, ela ainda usa esta pilha até o sistema dizer que acabou.
    return ::GetOverlappedResult(file, &operation, &size, TRUE) != 0;
}

[[nodiscard]] std::wstring wide(std::string_view utf8);
[[nodiscard]] std::string narrow(std::wstring_view text);

// O que identifica o monitor por trás de um nome como "\\.\DISPLAY1", que muda de uma vez para outra.
// O agente e a janela precisam chamar cada um do mesmo jeito.
[[nodiscard]] std::wstring monitorName(const std::wstring& device);

// Conta dona de um processo, na forma "S-1-5-21-…". Vazia quando o sistema não responde.
[[nodiscard]] std::wstring accountOf(HANDLE process);
[[nodiscard]] std::wstring currentAccount();

// Permissões escritas na linguagem do próprio Windows (SDDL), prontas para a criação de um objeto.
class Permissions {
  public:
    explicit Permissions(const std::wstring& sddl);
    ~Permissions();
    Permissions(const Permissions&) = delete;
    Permissions& operator=(const Permissions&) = delete;

    // Sem permissões válidas nada deve ser criado: o padrão do sistema seria aberto demais.
    [[nodiscard]] bool valid() const { return attributes_.lpSecurityDescriptor != nullptr; }
    [[nodiscard]] SECURITY_ATTRIBUTES* get() { return &attributes_; }

  private:
    SECURITY_ATTRIBUTES attributes_{sizeof(SECURITY_ATTRIBUTES), nullptr, FALSE};
};

} // namespace md::win
