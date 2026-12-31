// Tela virtual e toque pelo portal do XDG. Nunca aceita um monitor físico: se o ambiente devolver
// outra coisa que não uma saída virtual, a sessão é encerrada.
#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <thread>

#include "md/core/clock.hpp"
#include "md/core/types.hpp"

namespace md {

// Descritor de arquivo com posse única.
class UniqueFd {
  public:
    UniqueFd() = default;
    explicit UniqueFd(int fd) : fd_(fd) {}
    ~UniqueFd() { reset(); }
    UniqueFd(UniqueFd&& other) noexcept : fd_(other.release()) {}
    UniqueFd& operator=(UniqueFd&& other) noexcept {
        if (this != &other) {
            reset();
            fd_ = other.release();
        }
        return *this;
    }
    UniqueFd(const UniqueFd&) = delete;
    UniqueFd& operator=(const UniqueFd&) = delete;

    [[nodiscard]] int get() const { return fd_; }
    [[nodiscard]] bool valid() const { return fd_ >= 0; }
    int release() {
        const int fd = fd_;
        fd_ = -1;
        return fd;
    }
    void reset();

  private:
    int fd_ = -1;
};

// O que pedir ao ambiente de trabalho.
struct ScreenRequest {
    bool touch = false;
    // Oferece, na janela do sistema, a opção de não perguntar nas próximas vezes.
    bool remember = false;
    // Autorização lembrada antes. Se não valer mais, o sistema volta a perguntar.
    std::string token;
};

// O que o ambiente de trabalho concedeu.
struct ScreenGrant {
    std::uint32_t node = 0; // fluxo de vídeo no PipeWire
    // Identifica a saída virtual entre as regiões de toque. Vazio impede liberar o toque.
    std::string mappingId;
    // Canal de entrada, só quando o toque foi pedido e a pessoa aceitou.
    UniqueFd eis;
    // Só quando a pessoa mandou lembrar. Vale uma vez: o próximo uso devolve outro.
    std::string token;
};

// Capacidades anunciadas pelo portal.
struct PortalSupport {
    bool virtualScreen = false;
    bool touch = false;
    std::uint32_t screenCastVersion = 0;
    std::uint32_t remoteDesktopVersion = 0;
};
// Vazio quando o portal não respondeu no prazo. Ele às vezes trava por mais de um minuto, e isso não
// quer dizer que não haja suporte.
[[nodiscard]] std::optional<PortalSupport> queryPortal(Micros patience);

// Sessão do portal em thread própria. Destruir remove a saída virtual.
class PortalSession {
  public:
    // Chamados na thread do portal.
    struct Events {
        std::function<void(ScreenGrant)> granted;
        // PermissionDenied quando a pessoa recusou; Unsupported quando não há saída virtual;
        // Internal quando o portal caiu ou não respondeu.
        std::function<void(Reason)> failed;
        // O ambiente encerrou a sessão: a pessoa clicou em parar ou o compositor caiu.
        std::function<void()> revoked;
    };

    PortalSession(ScreenRequest request, Events events);
    ~PortalSession();
    PortalSession(const PortalSession&) = delete;
    PortalSession& operator=(const PortalSession&) = delete;

  private:
    class Worker;

    Events events_;
    UniqueFd wake_;
    std::atomic<bool> stopping_{false};
    std::thread thread_;
};

} // namespace md
