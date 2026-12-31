#include "layout.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <utility>
#include <vector>

#include "md/macos/displays.hpp"

namespace md {

using layout::Desktop;
using layout::Output;

namespace {

std::int32_t rounded(double value) {
    return static_cast<std::int32_t>(std::lround(value));
}

} // namespace

void DisplayBoard::add(VirtualDisplay& display, std::function<void()> reshaped) {
    const std::lock_guard lock(mutex_);
    own_.insert_or_assign(display.id(), Own{&display, std::move(reshaped)});
}

void DisplayBoard::remove(const VirtualDisplay& display) {
    const std::lock_guard lock(mutex_);
    own_.erase(display.id());
}

DisplayBoard::Own DisplayBoard::own(CGDirectDisplayID id) const {
    const std::lock_guard lock(mutex_);
    const auto found = own_.find(id);
    return found == own_.end() ? Own{} : found->second;
}

layout::Environment DisplayBoard::environment() {
    // O macOS guarda uma disposição para cada conjunto de monitores e a retoma quando uma tela chega ou
    // sai, mesmo que a pessoa tenha mudado os outros de lugar nesse meio-tempo.
    return {[this] { return read(); }, [this](const Desktop& wanted) { return apply(wanted); },
            true};
}

Desktop DisplayBoard::read() const {
    Desktop desktop;
    desktop.extent = [](double pixels, double scale) { return pixels / scale; };
    // A principal está sempre em (0, 0), e as que ficam à esquerda ou acima dela, abaixo disso.
    double left = 0;
    double top = 0;
    const std::lock_guard lock(mutex_); // as nossas não podem ser desfeitas no meio da leitura
    for (const CGDirectDisplayID id : displays::active()) {
        Output output;
        output.area = displays::areaOf(id);
        if (output.area.width < 1) continue; // acabou de ser desligada
        output.name = displays::nameOf(id);
        if (const auto found = own_.find(id); found != own_.end()) {
            VirtualDisplay::Shape shape = found->second.display->shape();
            output.serial = output.name;
            output.pixels = shape.pixels;
            output.scale = std::max(shape.pixels.width, shape.pixels.height) /
                           std::max(output.area.width, output.area.height);
            output.scales = std::move(shape.scales);
        } else {
            output.scale = displays::scaleOf(id);
            output.pixels = {rounded(output.area.width * output.scale),
                             rounded(output.area.height * output.scale)};
        }
        left = std::min(left, output.area.x);
        top = std::min(top, output.area.y);
        desktop.outputs.push_back(std::move(output));
    }
    for (Output& output : desktop.outputs) {
        output.area.x -= left;
        output.area.y -= top;
    }
    return desktop;
}

bool DisplayBoard::apply(const Desktop& wanted) const {
    struct Place {
        CGDirectDisplayID id;
        const Output* output;
    };
    std::vector<Place> places;
    for (const CGDirectDisplayID id : displays::active()) {
        const auto output = std::ranges::find(wanted.outputs, displays::nameOf(id), &Output::name);
        if (output != wanted.outputs.end()) places.push_back({id, &*output});
    }
    const auto principal = std::ranges::find(places, CGMainDisplayID(), &Place::id);
    // Uma delas saiu depois do retrato, e a mesa precisa de outro.
    if (places.size() != wanted.outputs.size() || principal == places.end()) return false;
    for (const Place& place : places) {
        if (!place.output->scaled) continue;
        const Own target = own(place.id);
        if (target.display == nullptr ||
            !target.display->reshape(place.output->pixels, place.output->scale)) {
            return false;
        }
        target.reshaped();
    }
    // Quem estiver em (0, 0) vira a principal, que é onde fica a barra de menus da pessoa.
    const RectF origin = principal->output->area;
    std::vector<displays::Change> changes;
    for (const Place& place : places) {
        const RectF& area = place.output->area;
        changes.push_back({displays::ChangeKind::Place, place.id, rounded(area.x - origin.x),
                           rounded(area.y - origin.y)});
    }
    return displays::change(changes);
}

} // namespace md
