// Arrumação das telas, igual em todos os ambientes. Ler e aplicar fica no arquivo de cada um.
#include "md/host/desk.hpp"

#include <algorithm>
#include <cmath>
#include <thread>
#include <utility>
#include <vector>

#include "md/core/clock.hpp"
#include "md/core/log.hpp"

namespace md {

using layout::Desktop;
using layout::Output;
using Arrangement = VirtualScreen::Arrangement;

namespace {

// Tempo para a saída existir com o tamanho pedido. No GNOME ela só nasce com a captura.
constexpr Micros kSettleLimit{2'000'000};
// E para sumir depois de fechada.
constexpr Micros kVanishLimit{1'000'000};
constexpr Millis kInterval{50};
// Bordas de escalas fracionárias são arredondadas, e nem todo ambiente arredonda igual.
constexpr double kTolerance = 1.5;

template <class Screens>
auto* find(Screens& desktop, const std::string& name) {
    const auto found = std::ranges::find(desktop.outputs, name, &Output::name);
    return found == desktop.outputs.end() ? nullptr : &*found;
}

bool samePoint(const Output& a, const Output& b) {
    return std::abs(a.area.x - b.area.x) <= kTolerance &&
           std::abs(a.area.y - b.area.y) <= kTolerance;
}
bool sameScale(const Output& a, const Output& b) {
    return std::abs(a.scale - b.scale) < 0.01;
}
bool same(const Output& a, const Output& b) {
    return a.pixels == b.pixels && samePoint(a, b) && sameScale(a, b);
}

double closestScale(const std::vector<double>& accepted, double wanted) {
    if (accepted.empty()) return wanted;
    return *std::ranges::min_element(accepted, {}, [&](double s) { return std::abs(s - wanted); });
}

// Sem um ponto escolhido, a tela fica onde está: o KDE lembra o lugar que a pessoa lhe deu pelos
// ajustes do sistema, e ela não espera que uma conexão nova o desfaça.
Spot completed(const std::optional<Spot>& wanted, const std::optional<Spot>& current) {
    if (wanted && (wanted->align || !current || current->side != wanted->side)) return *wanted;
    return current.value_or(Spot{});
}

// Nenhum ambiente aceita coordenadas negativas, e o GNOME também recusa um conjunto que não comece
// em zero. Deslocar todos juntos mantém a disposição entre eles.
void startAtZero(const std::vector<Output*>& outputs) {
    double x = outputs.front()->area.x;
    double y = outputs.front()->area.y;
    for (const Output* output : outputs) {
        x = std::min(x, output->area.x);
        y = std::min(y, output->area.y);
    }
    for (Output* output : outputs) {
        output->area.x -= x;
        output->area.y -= y;
    }
}

} // namespace

std::string screenAlias(std::int32_t number) {
    return "multidisplay:" + std::to_string(number);
}

// Uma mudança por vez. Enquanto dura, todos os dedos esperam e ninguém tira conclusões do que vê.
class Desk::Turn {
  public:
    explicit Turn(Desk& desk) : desk_(desk) {
        {
            const std::lock_guard lock(desk_.mutex_);
            ++desk_.turn_;
        }
        for (auto& [number, entry] : desk_.entries_) entry.screen.hold(true);
    }
    ~Turn() {
        for (auto& [number, entry] : desk_.entries_) entry.screen.hold(false);
        const std::lock_guard lock(desk_.mutex_);
        desk_.before_.reset();
        ++desk_.turn_;
    }
    Turn(const Turn&) = delete;
    Turn& operator=(const Turn&) = delete;

  private:
    Desk& desk_;
};

bool Desk::ours(const std::string& output) const {
    return std::ranges::any_of(
        entries_, [&](const auto& item) { return item.second.screen.output == output; });
}

// ---- O que a pessoa fez pelos ajustes do sistema ----

// Falso se alguma tela nossa sumiu: quem a fechou foi o ambiente, que também mexeu nas outras.
bool Desk::learn(const Desktop& now) {
    struct Seen {
        Entry& entry;
        const Output& output;
    };
    std::vector<Seen> seen;
    std::vector<Guest> guests;
    for (auto& [number, entry] : entries_) {
        if (!entry.spot) continue;
        const Output* output = find(now, entry.screen.output);
        if (output == nullptr) return false;
        seen.push_back({entry, *output});
        guests.push_back({screenAlias(number), *entry.spot, output->area});
    }
    std::vector<Monitor> monitors;
    bool shifted = false; // a pessoa também pode mover os monitores em volta da tela
    for (const Output& output : now.outputs) {
        if (ours(output.name)) continue;
        monitors.push_back({output.name, output.area});
        const Output* before = find(last_, output.name);
        shifted = shifted || before == nullptr || !same(*before, output);
    }
    const auto spots = spotsOf(guests, monitors);
    for (std::size_t i = 0; i < seen.size(); ++i) {
        auto& [entry, output] = seen[i];
        const Output* before = find(last_, output.name);
        if (before != nullptr && same(*before, output) && !shifted) continue;
        // Sem encostar em nada, como na diagonal, o lugar não tem descrição, e vale o pedido.
        if (!spots[i]) continue;
        Placement chosen{entry.wish->scale, spots[i]};
        // O GNOME arredonda a escala para uma que dê tamanho inteiro. Isso não é escolha da pessoa.
        if (before != nullptr && !sameScale(*before, output)) {
            chosen.scale = std::clamp(output.scale, 1.0, 3.0);
        }
        if (chosen.spot == entry.spot) chosen.spot = entry.wish->spot;
        entry.spot = spots[i];
        if (chosen == entry.wish) continue;
        entry.wish = chosen;
        entry.adjusted = true;
    }
    last_ = now;
    return true;
}

// O retrato de antes de uma mudança que fará o ambiente rearrumar tudo.
Desktop Desk::observe() {
    Desktop now = environment_.read();
    const std::lock_guard lock(mutex_);
    if (learn(now)) before_ = now;
    return now;
}

std::optional<Placement> Desk::placement(std::int32_t number) {
    std::unique_lock lock(mutex_);
    const auto found = entries_.find(number);
    if (found == entries_.end() || !found->second.spot) return std::nullopt;
    // No meio de uma mudança, o que se vê é obra do ambiente, e não da pessoa.
    if (const std::uint64_t turn = turn_; turn % 2 == 0) {
        lock.unlock();
        const Desktop now = environment_.read();
        lock.lock();
        if (turn == turn_) learn(now);
    }
    Entry& entry = found->second;
    entry.told = entry.wish;
    entry.adjusted = false;
    return entry.wish;
}

// ---- Entrada, mudança e saída ----

void Desk::join(std::int32_t number, Screen screen) {
    const std::string output = std::exchange(screen.output, {});
    const std::lock_guard lock(mutex_);
    name(entries_.insert_or_assign(number, Entry{std::move(screen)}).first->second, output);
}

// O ambiente reaproveita os nomes: a tela que ainda estava com este já não existe.
void Desk::name(Entry& entry, const std::string& output) {
    for (auto& [number, other] : entries_) {
        if (other.screen.output == output) other.screen.output.clear();
    }
    entry.screen.output = output;
}

void Desk::open(std::int32_t number, Size pixels, const std::function<bool()>& capture) {
    Entry& entry = entries_.at(number);
    const auto placed = [&] {
        if (capture()) return true;
        // Quando ela voltar à mesa, será arrumada como uma nova, no lugar pedido.
        const std::lock_guard lock(mutex_);
        entry.pixels = {};
        entry.spot.reset();
        return false;
    };
    if (!environment_.read || entry.pixels == pixels) {
        (void)placed();
        return;
    }
    const Turn turn(*this);
    // Na primeira tela do KDE não há o que saber antes, e perguntar atrasaria a imagem.
    const bool settled = std::ranges::any_of(
        entries_, [](const auto& item) { return item.second.spot.has_value(); });
    const Desktop before = environment_.shuffles || settled ? observe() : Desktop{};
    if (!placed()) return;
    entry.pixels = pixels;
    if (entry.screen.output.empty()) claim(entry, before);
    if (entry.wish) settle(number, environment_.read(), false);
}

void Desk::arrange(std::int32_t number, const Placement& placement) {
    if (!environment_.read) return;
    Entry& entry = entries_.at(number);
    if (!entry.pixels.valid()) {
        const std::lock_guard lock(mutex_);
        entry.wish = entry.told = placement;
        return;
    }
    const Turn turn(*this);
    Desktop now = environment_.read();
    bool moved = false;
    {
        const std::lock_guard lock(mutex_);
        learn(now);
        moved = entry.spot && placement.spot && placement.spot != entry.wish->spot;
        entry.wish = entry.told = placement;
        entry.adjusted = false;
    }
    settle(number, std::move(now), moved);
}

void Desk::leave(std::int32_t number, const std::function<void()>& close) {
    const auto forget = [&] {
        const std::lock_guard lock(mutex_);
        entries_.erase(number);
    };
    const auto left = entries_.find(number);
    const bool alone = std::ranges::none_of(entries_, [&](const auto& item) {
        return item.first != number && item.second.wish && !item.second.screen.dismissed();
    });
    if (!environment_.read || left == entries_.end() || alone) {
        forget();
        close();
        return;
    }
    const std::string output = left->second.screen.output;
    const Turn turn(*this);
    observe();
    forget();
    close();
    // Pedir uma mudança entre o fim de uma tela e a conta que o ambiente refaz em seguida derruba o
    // GNOME Shell.
    const Micros limit = SteadyClock::instance().now() + kVanishLimit;
    while (true) {
        Desktop now = environment_.read();
        const bool gone = find(now, output) == nullptr;
        if (gone && lay(std::move(now), std::nullopt, false)) return;
        if (SteadyClock::instance().now() > limit) break;
        std::this_thread::sleep_for(kInterval);
    }
    log::warn("tela", "as outras telas não voltaram ao lugar");
}

// O portal do GNOME não diz como a saída se chama: é a tela remota que não existia antes.
void Desk::claim(Entry& entry, const Desktop& before) {
    const Micros limit = SteadyClock::instance().now() + kSettleLimit;
    while (!entry.screen.dismissed() && SteadyClock::instance().now() < limit) {
        const Desktop now = environment_.read();
        const auto born = std::ranges::find_if(now.outputs, [&](const Output& output) {
            return !output.serial.empty() &&
                   !std::ranges::any_of(before.outputs,
                                        [&](const auto& o) { return o.serial == output.serial; });
        });
        if (born != now.outputs.end()) {
            const std::lock_guard lock(mutex_);
            return name(entry, born->name);
        }
        std::this_thread::sleep_for(kInterval);
    }
}

// ---- Arrumação ----

// Repete até a saída existir com o tamanho pedido e o ambiente obedecer.
void Desk::settle(std::int32_t number, Desktop now, bool moved) {
    const Entry& entry = entries_.at(number);
    const Micros limit = SteadyClock::instance().now() + kSettleLimit;
    while (true) {
        const Output* output = find(now, entry.screen.output);
        if (output != nullptr && output->pixels == entry.pixels && lay(now, number, moved)) return;
        if (entry.screen.dismissed()) return;
        if (SteadyClock::instance().now() > limit) break;
        std::this_thread::sleep_for(kInterval);
        now = environment_.read();
    }
    log::warn("tela", "não foi possível posicionar a saída virtual");
    // A janela mostra onde a tela está de verdade, e as outras não pagam por ela.
    const bool exists = find(now, entry.screen.output) != nullptr;
    const Arrangement result{exists ? entry.screen.output : "", *entry.told, std::nullopt};
    if (environment_.shuffles) (void)lay(std::move(now), std::nullopt, false);
    entry.screen.arranged(result);
}

// Abrir ou fechar uma tela nossa também tira os monitores do lugar que a pessoa lhes deu.
void Desk::restoreMonitors(Desktop& now) const {
    if (!before_) return;
    std::vector<std::pair<Output*, const Output*>> pairs;
    const auto foreign = [this](const Output& output) { return !ours(output.name); };
    for (Output& output : now.outputs) {
        if (!foreign(output)) continue;
        const Output* was = find(*before_, output.name);
        if (was == nullptr || was->pixels != output.pixels || !sameScale(*was, output)) return;
        pairs.emplace_back(&output, was);
    }
    for (const auto& [output, was] : pairs) output->area = was->area;
}

// Uma tentativa. `target` é a tela que causou a mudança; `moved`, que a pessoa a levou a outro lugar.
bool Desk::lay(Desktop now, std::optional<std::int32_t> target, bool moved) {
    const Desktop found = now;
    struct Seat {
        Entry& entry;
        Output& output;
        Guest guest;
    };
    std::vector<Seat> seats;
    std::vector<Output*> all;
    std::size_t chosen = 0;
    {
        const std::lock_guard lock(mutex_);
        std::vector<Monitor> seen;
        for (const Output& output : now.outputs) {
            if (!ours(output.name)) seen.push_back({output.name, output.area});
        }
        restoreMonitors(now);
        std::vector<Monitor> monitors;
        for (Output& output : now.outputs) {
            if (ours(output.name)) continue;
            monitors.push_back({output.name, output.area});
            all.push_back(&output);
        }
        for (auto& [number, entry] : entries_) {
            Output* output = entry.wish ? find(now, entry.screen.output) : nullptr;
            if (output == nullptr) continue;
            if (number == target) chosen = seats.size();
            seats.push_back({entry, *output, {screenAlias(number), {}, output->area}});
            all.push_back(output);
        }
        if (seats.empty()) return true;
        const auto present = [&](const Spot& spot) {
            return std::ranges::find(monitors, spot.neighbor, &Monitor::name) != monitors.end() ||
                   std::ranges::any_of(
                       seats, [&](const Seat& seat) { return seat.guest.name == spot.neighbor; });
        };
        std::vector<Guest> guests;
        for (Seat& seat : seats) {
            const Placement& wish = *seat.entry.wish;
            Output& output = seat.output;
            seat.guest.spot = completed(wish.spot, spotOf(output.area, seen));
            // Com o vizinho ausente, ela fica onde já está, e o pedido espera por ele.
            const bool waiting = !seat.guest.spot.neighbor.empty() && !present(seat.guest.spot);
            if (waiting && seat.entry.spot && present(*seat.entry.spot)) {
                seat.guest.spot = *seat.entry.spot;
            }
            output.scale = closestScale(output.scales, wish.scale);
            const auto points = [&](std::int32_t length) {
                return std::round(now.extent(length, output.scale));
            };
            seat.guest.area.width = points(output.pixels.width);
            seat.guest.area.height = points(output.pixels.height);
            guests.push_back(seat.guest);
        }
        if (moved) {
            arrangeOne(guests, chosen, monitors);
        } else {
            arrangeAll(guests, monitors);
        }
        for (std::size_t i = 0; i < seats.size(); ++i) seats[i].output.area = guests[i].area;
    }
    startAtZero(all);
    // Cada mudança faz as telas piscarem. Se tudo já está no lugar, nada é pedido.
    bool needed = false;
    for (std::size_t i = 0; i < now.outputs.size(); ++i) {
        Output& output = now.outputs[i];
        output.moved = !samePoint(output, found.outputs[i]);
        output.scaled = !sameScale(output, found.outputs[i]);
        needed = needed || output.moved || output.scaled;
    }
    if (needed && !environment_.apply(now)) return false;
    // Um pedido aceito nem sempre é cumprido, e a pessoa precisa saber.
    const Desktop result = needed ? environment_.read() : found;
    const auto obeyed = [&](const Seat& seat) {
        const Output* output = find(result, seat.output.name);
        return output != nullptr && same(*output, seat.output);
    };
    if (target ? !obeyed(seats[chosen]) : !std::ranges::all_of(seats, obeyed)) return false;

    std::vector<std::pair<const Screen*, Arrangement>> news;
    {
        const std::lock_guard lock(mutex_);
        std::vector<Monitor> monitors;
        for (const Output& output : result.outputs) {
            if (!ours(output.name)) monitors.push_back({output.name, output.area});
        }
        std::vector<Guest> guests;
        for (Seat& seat : seats) {
            const Output* output = find(result, seat.output.name);
            seat.guest.area = output != nullptr ? output->area : seat.output.area;
            guests.push_back(seat.guest);
        }
        const auto spots = spotsOf(guests, monitors);
        for (std::size_t i = 0; i < seats.size(); ++i) {
            Entry& entry = seats[i].entry;
            entry.spot = spots[i];
            std::optional<Spot>& wish = entry.wish->spot;
            const bool waiting =
                wish && !wish->neighbor.empty() &&
                std::ranges::find(monitors, wish->neighbor, &Monitor::name) == monitors.end() &&
                std::ranges::find(guests, wish->neighbor, &Guest::name) == guests.end();
            const bool done = obeyed(seats[i]);
            if (done && !waiting && wish != spots[i]) {
                wish = spots[i];
                // Quem estava apoiada na que saiu passou a depender de outra, e isso não se perde.
                entry.adjusted = entry.adjusted || moved;
            }
            const std::optional<Placement> settled = done ? entry.wish : std::nullopt;
            news.emplace_back(&entry.screen, Arrangement{entry.screen.output, *entry.told, settled,
                                                         std::exchange(entry.adjusted, false)});
            entry.told = entry.wish;
        }
        last_ = result;
    }
    for (const auto& [screen, arrangement] : news) screen->arranged(arrangement);
    return true;
}

} // namespace md
