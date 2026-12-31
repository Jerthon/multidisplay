// Aviso que interrompe um poll() em outra thread. É um pipe, e não o eventfd do Linux, para o mesmo
// código servir também aos sistemas da Apple.
#pragma once

#include <array>

#include <fcntl.h>
#include <unistd.h>

namespace md {

// Um processo filho não herda o descritor, e nenhuma operação nele bloqueia. Onde o sistema oferece isso
// já na criação, é melhor pedir lá: um filho criado nesse meio-tempo o herdaria.
inline void makePrivate(int descriptor) {
    ::fcntl(descriptor, F_SETFD, FD_CLOEXEC);
    ::fcntl(descriptor, F_SETFL, ::fcntl(descriptor, F_GETFL) | O_NONBLOCK);
}

class Wake {
  public:
    Wake() {
#ifdef __APPLE__
        if (::pipe(ends_.data()) != 0) return;
        for (const int end : ends_) makePrivate(end);
#else
        (void)!::pipe2(ends_.data(), O_CLOEXEC | O_NONBLOCK);
#endif
    }
    ~Wake() {
        for (const int end : ends_) ::close(end);
    }
    Wake(const Wake&) = delete;
    Wake& operator=(const Wake&) = delete;

    // Fica pronto para leitura depois de raise().
    [[nodiscard]] int descriptor() const { return ends_[0]; }
    // Qualquer thread. Com o pipe cheio, já há um aviso pendente.
    void raise() const {
        const char mark = 1;
        (void)!::write(ends_[1], &mark, sizeof mark);
    }
    void clear() const {
        std::array<char, 64> marks{};
        while (::read(ends_[0], marks.data(), marks.size()) > 0) {
        }
    }

  private:
    std::array<int, 2> ends_{-1, -1};
};

} // namespace md
