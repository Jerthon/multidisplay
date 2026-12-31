// Geometria do encaixe entre telas.
#include "md/core/arrangement.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace md {
namespace {

constexpr std::array<std::string_view, 4> kSideNames{"right", "left", "above", "below"};
constexpr std::array<std::string_view, 3> kAlignNames{"start", "center", "end"};
constexpr std::array<Side, 4> kSides{Side::Right, Side::Left, Side::Above, Side::Below};
constexpr std::array<Align, 3> kAligns{Align::Start, Align::Center, Align::End};

// Trecho mínimo em comum, como fração da menor das duas bordas. Encostadas só pela quina, as telas
// parecem juntas e o ponteiro não passa de uma para a outra.
constexpr double kContact = 0.125;
// A escala fracionária arredonda as bordas, e telas encostadas aparecem com até um ponto entre si.
constexpr double kTolerance = 1.0;
// No teclado, manter a linha pesa mais do que a distância: a seta para a esquerda leva ao outro
// lado do monitor, e não à quina mais próxima.
constexpr double kDeviation = 100.0;

// Começo e tamanho de uma tela ao longo da borda em que as duas encostam.
struct Extent {
    double start = 0.0;
    double length = 0.0;
};

bool sideways(Side side) {
    return side == Side::Right || side == Side::Left;
}

Extent along(const RectF& area, Side side) {
    return sideways(side) ? Extent{area.y, area.height} : Extent{area.x, area.width};
}

double aligned(Align align, Extent edge, double length) {
    switch (align) {
    case Align::Start: break;
    case Align::Center: return std::round(edge.start + (edge.length - length) / 2);
    case Align::End: return edge.start + edge.length - length;
    }
    return edge.start;
}

double withContact(double start, double length, Extent edge) {
    const double shared = kContact * std::min(length, edge.length);
    return std::clamp(start, edge.start + shared - length, edge.start + edge.length - shared);
}

// Encosta uma tela na borda de um monitor, começando em `start`.
RectF attach(const RectF& monitor, Side side, Extent own, double across) {
    switch (side) {
    case Side::Right: return {monitor.x + monitor.width, own.start, across, own.length};
    case Side::Left: return {monitor.x - across, own.start, across, own.length};
    case Side::Above: return {own.start, monitor.y - across, own.length, across};
    case Side::Below: return {own.start, monitor.y + monitor.height, own.length, across};
    }
    return {};
}

bool overlaps(const RectF& a, const RectF& b) {
    return a.x + a.width > b.x + kTolerance && b.x + b.width > a.x + kTolerance &&
           a.y + a.height > b.y + kTolerance && b.y + b.height > a.y + kTolerance;
}

bool isFree(const RectF& area, std::span<const Monitor> monitors) {
    return std::ranges::none_of(monitors,
                                [&](const Monitor& other) { return overlaps(area, other.area); });
}

// O monitor além do qual não há mais nenhum. Encostar nele está sempre livre.
const Monitor& outermost(std::span<const Monitor> monitors, Side side) {
    return *std::ranges::max_element(monitors, {}, [side](const Monitor& monitor) {
        const RectF& area = monitor.area;
        switch (side) {
        case Side::Right: return area.x + area.width;
        case Side::Left: return -area.x;
        case Side::Above: return -area.y;
        case Side::Below: return area.y + area.height;
        }
        return 0.0;
    });
}

Spot describe(const Monitor& monitor, Side side, Extent own) {
    const Extent edge = along(monitor.area, side);
    const auto distance = [&](Align align) { return own.start - aligned(align, edge, own.length); };
    const Align closest = *std::ranges::min_element(
        kAligns, {}, [&](Align align) { return std::abs(distance(align)); });
    const double shift = distance(closest);
    return {side, closest, std::abs(shift) <= kTolerance ? 0.0 : shift, monitor.name};
}

Size sizeOf(const RectF& area) {
    return {static_cast<std::int32_t>(std::lround(area.width)),
            static_cast<std::int32_t>(std::lround(area.height))};
}

bool among(std::span<const Monitor> screens, const std::string& name) {
    return std::ranges::find(screens, name, &Monitor::name) != screens.end();
}

// O maior trecho de borda em comum com um monitor e o lugar descrito a partir dele.
struct Contact {
    double shared = 0.0;
    Spot spot;
};

Contact contactWith(const Monitor& monitor, const RectF& area) {
    Contact best;
    for (const Side side : kSides) {
        const Extent own = along(area, side);
        const Extent edge = along(monitor.area, side);
        const double shared = std::min(own.start + own.length, edge.start + edge.length) -
                              std::max(own.start, edge.start);
        const RectF joined =
            attach(monitor.area, side, own, sideways(side) ? area.width : area.height);
        const bool touching =
            std::abs(joined.x - area.x) <= kTolerance && std::abs(joined.y - area.y) <= kTolerance;
        if (touching && shared > best.shared) best = {shared, describe(monitor, side, own)};
    }
    return best;
}

// Verdadeiro quando o lugar leva exatamente a esta área, sem precisar de mais contato.
bool leadsTo(const Spot& spot, const RectF& area, const Monitor& neighbor) {
    const RectF result = areaAt(spot, sizeOf(area), {&neighbor, 1});
    return std::abs(result.x - area.x) <= kTolerance && std::abs(result.y - area.y) <= kTolerance;
}

// A tela está onde pediu, ao lado de uma destas.
bool asAsked(const Guest& guest, std::span<const Monitor> screens) {
    const auto neighbor = std::ranges::find(screens, guest.spot.neighbor, &Monitor::name);
    return neighbor != screens.end() && guest.spot.align &&
           leadsTo(guest.spot, guest.area, *neighbor);
}

// O lugar de uma área, descrito por uma das telas que já têm apoio. Vazio se nenhuma serve.
std::optional<Spot> restingOn(std::span<const Monitor> known, const RectF& area) {
    Contact best;
    for (const Monitor& neighbor : known) {
        Contact contact = contactWith(neighbor, area);
        if (contact.shared > best.shared && leadsTo(contact.spot, area, neighbor)) {
            best = std::move(contact);
        }
    }
    if (best.shared <= 0.0) return std::nullopt;
    return best.spot;
}

template <class E, std::size_t N>
std::optional<E> parse(const std::array<std::string_view, N>& names, std::string_view text) {
    const auto found = std::ranges::find(names, text);
    if (found == names.end()) return std::nullopt;
    return static_cast<E>(found - names.begin());
}

} // namespace

RectF areaAt(const Spot& spot, Size size, std::span<const Monitor> monitors) {
    const double width = size.width;
    const double height = size.height;
    if (monitors.empty()) return {0, 0, width, height};
    const double length = sideways(spot.side) ? height : width;
    const double across = sideways(spot.side) ? width : height;
    const auto beside = [&](const Monitor& monitor) {
        const Extent edge = along(monitor.area, spot.side);
        const double start = aligned(spot.align.value_or(Align::Start), edge, length) + spot.shift;
        const double kept = std::round(withContact(start, length, edge));
        return attach(monitor.area, spot.side, {kept, length}, across);
    };
    const auto neighbor = std::ranges::find(monitors, spot.neighbor, &Monitor::name);
    if (neighbor != monitors.end()) {
        const RectF area = beside(*neighbor);
        if (isFree(area, monitors)) return area;
    }
    return beside(outermost(monitors, spot.side));
}

std::optional<Spot> spotOf(const RectF& area, std::span<const Monitor> monitors) {
    Contact best;
    for (const Monitor& monitor : monitors) {
        Contact contact = contactWith(monitor, area);
        if (contact.shared > best.shared) best = std::move(contact);
    }
    if (best.shared <= 0.0) return std::nullopt;
    return best.spot;
}

Spot nearestSpot(const RectF& dragged, std::span<const Monitor> monitors, double magnet) {
    Spot best;
    double shortest = std::numeric_limits<double>::infinity();
    for (const Monitor& monitor : monitors) {
        for (const Side side : kSides) {
            const Extent edge = along(monitor.area, side);
            const Extent own = along(dragged, side);
            const double across = sideways(side) ? dragged.width : dragged.height;
            // A distância conta a partir de `reached`: o ímã não pode fazer um lado parecer mais
            // longe e entregar a tela ao vizinho.
            const auto offer = [&](double start, double reached) {
                const RectF asked = attach(monitor.area, side, {reached, own.length}, across);
                const double distance = std::hypot(asked.x - dragged.x, asked.y - dragged.y);
                const RectF area = attach(monitor.area, side, {start, own.length}, across);
                if (distance >= shortest || !isFree(area, monitors)) return;
                shortest = distance;
                best = describe(monitor, side, {start, own.length});
            };
            const double hand = std::round(withContact(own.start, own.length, edge));
            const double shift = describe(monitor, side, {hand, own.length}).shift;
            if (std::abs(shift) <= magnet) offer(hand - shift, hand);
            // Rente a outro monitor: é onde ela para com o caminho tomado, e a quina também prende.
            for (const Monitor& other : monitors) {
                const Extent taken = along(other.area, side);
                for (const double start : {taken.start - own.length, taken.start + taken.length}) {
                    if (withContact(start, own.length, edge) != start) continue;
                    offer(start, std::abs(start - hand) <= magnet ? hand : start);
                }
            }
            offer(hand, hand); // por último: no empate, vale quem está preso
        }
    }
    return best;
}

Spot nextSpot(const Spot& from, Size size, std::span<const Monitor> monitors, Side direction) {
    const RectF current = areaAt(from, size, monitors);
    Spot best = from;
    double cheapest = std::numeric_limits<double>::infinity();
    for (const Monitor& monitor : monitors) {
        for (const Side side : kSides) {
            for (const Align align : kAligns) {
                const RectF area = areaAt({side, align, 0.0, monitor.name}, size, monitors);
                const double right = area.x - current.x;
                const double down = area.y - current.y;
                const double ahead = sideways(direction) ? right : down;
                const double advance =
                    direction == Side::Right || direction == Side::Below ? ahead : -ahead;
                const double deviation = std::abs(sideways(direction) ? down : right);
                const double cost = advance + kDeviation * deviation;
                if (advance <= kTolerance || cost >= cheapest) continue;
                cheapest = cost;
                best = spotOf(area, monitors).value_or(from);
            }
        }
    }
    return best;
}

void arrangeAll(std::span<Guest> guests, std::span<const Monitor> monitors) {
    std::vector<Monitor> placed(monitors.begin(), monitors.end());
    std::vector<Guest*> waiting;
    for (Guest& guest : guests) waiting.push_back(&guest);
    while (!waiting.empty()) {
        auto end = std::stable_partition(waiting.begin(), waiting.end(), [&](const Guest* guest) {
            return among(placed, guest->spot.neighbor);
        });
        if (end == waiting.begin()) {
            // Ninguém tem onde se apoiar. Uma vai para a borda mais externa: de preferência uma cuja
            // vizinha não veio, porque outras podem estar esperando justamente por ela.
            const auto orphan = std::ranges::find_if(waiting, [&](const Guest* guest) {
                return std::ranges::none_of(waiting, [&](const Guest* other) {
                    return other->name == guest->spot.neighbor;
                });
            });
            if (orphan != waiting.end()) std::rotate(waiting.begin(), orphan, orphan + 1);
            ++end;
        }
        for (auto next = waiting.begin(); next != end; ++next) {
            Guest& guest = **next;
            guest.area = areaAt(guest.spot, sizeOf(guest.area), placed);
            placed.push_back({guest.name, guest.area});
        }
        waiting.erase(waiting.begin(), end);
    }
}

void arrangeOne(std::span<Guest> guests, std::size_t moved, std::span<const Monitor> monitors) {
    std::vector<Monitor> placed(monitors.begin(), monitors.end());
    std::vector<Guest*> loose; // ainda sem apoio
    for (Guest& guest : guests) {
        if (&guest != &guests[moved]) loose.push_back(&guest);
    }
    const auto put = [&](Guest& guest, const RectF& area) {
        guest.area = area;
        placed.push_back({guest.name, area});
    };
    // Onde estão, elas encostam em alguém já arrumado?
    const auto keep = [&] {
        while (std::erase_if(loose, [&](Guest* guest) {
                   const bool fits = (asAsked(*guest, placed) || restingOn(placed, guest->area)) &&
                                     isFree(guest->area, placed);
                   if (fits) put(*guest, guest->area);
                   return fits;
               }) > 0) {
        }
    };
    const auto pull = [&] {
        while (!loose.empty()) {
            Guest& guest = *loose.front();
            loose.erase(loose.begin());
            put(guest, areaAt(nearestSpot(guest.area, placed, 0), sizeOf(guest.area), placed));
            keep();
        }
    };
    Guest& chosen = guests[moved];
    keep();
    // O vizinho escolhido pode ser uma das que só se apoiavam nela, e então ele é que vai antes.
    if (std::ranges::any_of(
            loose, [&](const Guest* guest) { return guest->name == chosen.spot.neighbor; })) {
        pull();
    }
    put(chosen, areaAt(chosen.spot, sizeOf(chosen.area), placed));
    keep();
    pull();
}

std::vector<std::optional<Spot>> spotsOf(std::span<const Guest> guests,
                                         std::span<const Monitor> monitors) {
    std::vector<std::optional<Spot>> spots(guests.size());
    std::vector<Monitor> known(monitors.begin(), monitors.end());
    std::vector<Monitor> all = known;
    for (const Guest& guest : guests) all.push_back({guest.name, guest.area});
    const auto describeOne = [&](auto&& describe) {
        for (std::size_t i = 0; i < guests.size(); ++i) {
            if (spots[i]) continue;
            spots[i] = describe(guests[i]);
            if (!spots[i]) continue;
            known.push_back({guests[i].name, guests[i].area});
            return true;
        }
        return false;
    };
    using Described = std::optional<Spot>;
    const auto asked = [&](const Guest& guest) {
        return asAsked(guest, known) ? Described(guest.spot) : std::nullopt;
    };
    const auto elsewhere = [&](const Guest& guest) {
        return asAsked(guest, all) ? std::nullopt : restingOn(known, guest.area);
    };
    const auto touching = [&](const Guest& guest) { return restingOn(known, guest.area); };
    // Quem está onde pediu espera pela vizinha, para ficar com as mesmas palavras. Só se uma depende
    // da outra é que elas mudam.
    while (describeOne(asked) || describeOne(elsewhere) || describeOne(touching)) {
    }
    // Quem a pessoa deixou preso por um fio nos ajustes do sistema só tem uma descrição aproximada.
    for (std::size_t i = 0; i < guests.size(); ++i) {
        if (!spots[i]) spots[i] = spotOf(guests[i].area, known);
    }
    return spots;
}

std::string_view toString(Side value) {
    return kSideNames[static_cast<std::size_t>(value)];
}
std::string_view toString(Align value) {
    return kAlignNames[static_cast<std::size_t>(value)];
}
std::optional<Side> sideFromString(std::string_view text) {
    return parse<Side>(kSideNames, text);
}
std::optional<Align> alignFromString(std::string_view text) {
    return parse<Align>(kAlignNames, text);
}

} // namespace md
