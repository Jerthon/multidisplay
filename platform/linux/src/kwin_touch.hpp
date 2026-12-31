// Toque no KDE. Um dedo cancelado sobre a barra de título de uma janela deixa o KWin à espera do fim
// dele, e até lá nenhum outro toque chega a lugar nenhum. Só um dedo com o mesmo número encerra a
// espera, e a libei nunca repete um número (decisão 0015).
#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "ei_channel.hpp"
#include "md/core/clock.hpp"
#include "md/linux/screen_touch.hpp"

namespace md {

// Os dedos de todos os aparelhos, que o KWin trata como se fossem de uma tela só. Cada aparelho tem o
// próprio canal, e nada garante a ordem entre dois: um número só volta a ficar livre quando o KWin
// confirma que leu o fim do dedo.
class KwinFingers {
  public:
    KwinFingers() = default;
    // Um programa que já saiu pode ter deixado o KWin preso a qualquer um destes números.
    KwinFingers(std::uint32_t first, std::uint32_t last);

    // O menor número livre.
    [[nodiscard]] std::uint32_t take();
    void give(std::uint32_t finger);

    // Dedos cujo fim quem os encostou não conseguiu mostrar. O próximo que puder cuida deles.
    void leave(std::uint32_t finger);
    [[nodiscard]] std::vector<std::uint32_t> takeLeft();

    // O KWin não cancela um dedo só: cancela todos, inclusive os dos outros aparelhos, que são avisados.
    void cancelled();
    [[nodiscard]] std::uint32_t cancellations() const { return cancellations_; }

    // Enquanto um aparelho pedir, ninguém encosta em nenhum: o KWin pode cancelar um dedo que acabou de
    // chegar, e a janela de um que se perdeu pode se prender ao próximo.
    void hush(bool on) { hushing_ += on ? 1 : -1; }
    [[nodiscard]] bool quiet() const { return hushing_ > 0; }

    // Campainha (eventfd) por onde cada aparelho é avisado.
    void join(int bell);
    void part(int bell);

  private:
    std::mutex mutex_;
    std::set<std::uint32_t> taken_;
    std::vector<std::uint32_t> left_;
    std::set<int> bells_;
    std::atomic<std::uint32_t> cancellations_{0};
    std::atomic<int> hushing_{0};
};

class KwinTouch final : public ScreenTouch {
  public:
    KwinTouch(UniqueFd channel, std::string mappingId, KwinFingers& fingers, Changed changed);
    // Espera o KWin ver o fim de todos os dedos, o que leva até 0,6 s depois de um cancelamento.
    ~KwinTouch() override;

    void down(std::uint8_t id, PointF position) override;
    void move(std::uint8_t id, PointF position) override;
    void up(std::uint8_t id) override;
    void cancel(std::uint8_t id) override;
    void frame() override;
    [[nodiscard]] bool ready(TouchPhase next) const override;
    void hold(Change change, bool ongoing) override;
    [[nodiscard]] std::optional<RectF> region() const override;

  private:
    // Um dedo, da hora em que encosta até o KWin confirmar que leu o fim dele.
    struct Contact {
        std::uint32_t finger = 0;
        std::uint32_t since = 0;      // cancelamentos até ele encostar
        std::uint64_t receipt = 0;    // a confirmação que ele espera
        std::optional<Micros> landed; // hora em que o KWin já o tinha visto encostar
    };

    void run();
    void drop();
    void doubt(const Contact& contact);
    void doubtAll();
    [[nodiscard]] std::optional<Micros> tend(Micros now);
    void check(Micros now);
    void recover(Micros now);
    void inherit();
    [[nodiscard]] std::optional<Micros> cure(Micros now);
    void show();
    void abandon();
    void hush(bool on);
    void flush();
    [[nodiscard]] std::size_t pressed() const;

    KwinFingers& fingers_;
    const Changed changed_;
    UniqueFd wake_;
    mutable std::mutex mutex_;      // guarda tudo o que vem abaixo
    std::optional<Micros> leaveBy_; // quem encerra espera o KWin só até aqui
    EiChannel channel_;
    std::array<std::optional<Contact>, kMaxContacts> contacts_{};
    std::vector<Contact> leaving_;  // já saíram, e falta o KWin confirmar
    std::vector<Contact> doubts_;   // o KWin pode não ver o fim deles
    std::array<bool, 2> ongoing_{}; // por Change
    Micros landing_{0};             // do último dedo
    bool hurried_ = false;          // todos os dedos encostaram quase juntos
    bool gesture_ = false;          // e foram bastantes para o KWin tomar o gesto para si
    bool asking_ = false;           // o próximo quadro pede uma confirmação
    std::uint32_t losses_ = 0;      // do canal, já tratadas
    bool stranded_ = false;         // um dedo ficou em um dispositivo que o KWin trocou
    std::uint64_t probe_ = 0;       // confirmação de que o temporizador do KWin já passou
    std::uint64_t cured_ = 0;       // e de que ele viu o fim dos que estavam em dúvida
    bool hushing_ = false;
    std::thread thread_;
};

} // namespace md
