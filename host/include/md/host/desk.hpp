// A mesa: as telas dos aparelhos entre os monitores da pessoa. Quando uma nasce, gira ou some,
// sobra um vão entre as outras, e o GNOME ainda tira todas do lugar. Por isso são arrumadas juntas.
#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <string>

#include "md/host/layout.hpp"
#include "md/host/platform.hpp"

namespace md {

// Como as outras telas se referem à de um aparelho: o nome da saída muda a cada conexão; este, não.
[[nodiscard]] std::string screenAlias(std::int32_t number);

// Salvo `placement()`, tudo roda na fila da área de trabalho.
class Desk {
  public:
    // A tela de um aparelho.
    struct Screen {
        std::string output; // como o ambiente a chama; vazio quando ele não diz
        // Os dedos saem e esperam enquanto as telas mudam de lugar.
        std::function<void(bool ongoing)> hold;
        std::function<void(const VirtualScreen::Arrangement&)> arranged;
        std::function<bool()> dismissed; // vai fechar, e arrumá-la seria à toa
    };

    explicit Desk(layout::Environment environment) : environment_(std::move(environment)) {}
    Desk(const Desk&) = delete;
    Desk& operator=(const Desk&) = delete;

    // O portal concedeu a saída do aparelho deste número.
    void join(std::int32_t number, Screen screen);
    // Começa a captura, que é quando a saída assume o tamanho pedido, e arruma a mesa. `capture` diz se a
    // tela tem lugar nela: repetindo outra, ou sem abrir, não tem.
    void open(std::int32_t number, Size pixels, const std::function<bool()>& capture);
    // Leva a tela a um lugar e avisa por `arranged`. Antes da primeira captura, só anota o pedido.
    void arrange(std::int32_t number, const Placement& placement);
    // Fecha a saída e tapa o vão que ela deixaria entre as outras.
    void leave(std::int32_t number, const std::function<void()>& close);

    // O pedido em vigor ou, se a pessoa mexeu nas telas pelos ajustes do sistema, o que ela escolheu.
    // Vazio antes de a tela ser arrumada. Qualquer thread; pode levar alguns décimos de segundo.
    [[nodiscard]] std::optional<Placement> placement(std::int32_t number);

  private:
    struct Entry {
        Screen screen;
        Size pixels{};                   // vazio até a primeira captura
        std::optional<Placement> wish{}; // o lugar pedido
        std::optional<Placement> told{}; // o último de que o dono dela sabe
        std::optional<Spot> spot{};      // onde ela ficou; vazio até ser arrumada
        bool adjusted = false;           // o pedido mudou sem ter vindo do dono dela
    };
    class Turn;

    [[nodiscard]] bool ours(const std::string& output) const;
    void name(Entry& entry, const std::string& output);
    layout::Desktop observe();
    bool learn(const layout::Desktop& now);
    void restoreMonitors(layout::Desktop& now) const;
    void claim(Entry& entry, const layout::Desktop& before);
    void settle(std::int32_t number, layout::Desktop now, bool moved);
    bool lay(layout::Desktop now, std::optional<std::int32_t> target, bool moved);

    const layout::Environment environment_;
    std::mutex mutex_; // só por causa de placement(): a fila já serializa o resto
    std::map<std::int32_t, Entry> entries_;
    layout::Desktop last_; // como a última arrumação deixou as telas
    // Como estavam antes da mudança em andamento. Vazio se o ambiente já tinha mexido nelas.
    std::optional<layout::Desktop> before_;
    std::uint64_t turn_ = 0; // ímpar durante uma mudança
};

} // namespace md
