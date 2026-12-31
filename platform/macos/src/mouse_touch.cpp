#include "md/macos/mouse_touch.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

#include "md/core/viewport.hpp"

namespace md {
namespace {

// Um dedo parado treme mais do que isto só em telas muito pequenas.
constexpr double kSlack = 6.0;
// O que o macOS usa por padrão para o clique duplo, com a folga que um dedo precisa.
constexpr Micros kDoubleClick{500'000};
constexpr double kDoubleClickReach = 20.0;

double distance(PointF a, PointF b) {
    return std::hypot(a.x - b.x, a.y - b.y);
}

// Sem isto, cada toque deixaria o mouse de verdade sem responder por um quarto de segundo.
CGEventSourceRef quietSource() {
    CGEventSourceRef source = CGEventSourceCreate(kCGEventSourceStateHIDSystemState);
    if (source != nullptr) CGEventSourceSetLocalEventsSuppressionInterval(source, 0.0);
    return source;
}

} // namespace

MouseTouch::MouseTouch(Area area, Post post, const Clock& clock)
    : where_(std::move(area)), post_(std::move(post)), clock_(clock), source_(quietSource()) {}

MouseTouch::~MouseTouch() {
    const std::lock_guard lock(mutex_);
    letGo();
}

void MouseTouch::deliver(CGEventRef event) {
    CGEventPost(kCGHIDEventTap, event);
}

void MouseTouch::hold(Change change, bool ongoing) {
    const std::lock_guard lock(mutex_);
    if (ongoing) letGo();
    (change == Change::Picture ? picture_ : placement_) = ongoing;
}

bool MouseTouch::ready(TouchPhase next) const {
    const std::lock_guard lock(mutex_);
    return next != TouchPhase::Down || !held();
}

// ---- Dedos ----

void MouseTouch::down(std::uint8_t id, PointF position) {
    const std::lock_guard lock(mutex_);
    if (held()) return;
    // A pessoa pode ter mudado a tela de lugar desde o último toque. Durante um, ela não muda.
    const bool first = fingers() == 0;
    if (first) area_ = where_();
    const std::optional<PointF> point = toOutput(position, area_);
    if (!point) return;
    if (gesture_ == Gesture::Drag) release(center());
    contacts_[id] = point;
    if (first) {
        gesture_ = Gesture::Tap;
        origin_ = *point;
        begunAt_ = clock_.now();
        mouse(kCGEventMouseMoved, origin_);
        return;
    }
    gesture_ = Gesture::Scroll;
    center_ = center();
    carry_ = {};
}

void MouseTouch::move(std::uint8_t id, PointF position) {
    const std::lock_guard lock(mutex_);
    const std::optional<PointF> point = toOutput(position, area_);
    if (!contacts_[id] || !point) return;
    contacts_[id] = point;
    if (gesture_ == Gesture::Tap && distance(*point, origin_) > kSlack) {
        gesture_ = Gesture::Drag;
        press();
    }
    if (gesture_ == Gesture::Drag) mouse(kCGEventLeftMouseDragged, *point);
}

void MouseTouch::lift(std::uint8_t id, bool cancelled) {
    const std::lock_guard lock(mutex_);
    if (!contacts_[id]) return;
    if (gesture_ == Gesture::Scroll) scroll(); // o que os dedos andaram antes de este sair
    const PointF point = *std::exchange(contacts_[id], std::nullopt);
    if (gesture_ == Gesture::Drag) release(point);
    if (gesture_ == Gesture::Tap && !cancelled) click();
    const int left = fingers();
    if (left < 2) gesture_ = left == 0 ? Gesture::None : Gesture::Spent;
    center_ = center();
}

void MouseTouch::frame() {
    const std::lock_guard lock(mutex_);
    if (gesture_ == Gesture::Scroll) scroll();
}

int MouseTouch::fingers() const {
    return static_cast<int>(std::ranges::count_if(
        contacts_, [](const std::optional<PointF>& contact) { return contact.has_value(); }));
}

PointF MouseTouch::center() const {
    PointF sum;
    for (const std::optional<PointF>& contact : contacts_) {
        if (!contact) continue;
        sum.x += contact->x;
        sum.y += contact->y;
    }
    const int count = std::max(fingers(), 1);
    return {sum.x / count, sum.y / count};
}

// ---- Mouse ----

void MouseTouch::press() {
    const bool repeated = tappedAt_ && begunAt_ - *tappedAt_ <= kDoubleClick &&
                          distance(origin_, tapped_) <= kDoubleClickReach;
    clicks_ = repeated ? clicks_ + 1 : 1;
    mouse(kCGEventLeftMouseDown, origin_);
}

void MouseTouch::release(PointF point) {
    mouse(kCGEventLeftMouseUp, point);
    tappedAt_.reset();
}

void MouseTouch::click() {
    press();
    release(origin_);
    tapped_ = origin_;
    tappedAt_ = clock_.now();
}

// O conteúdo acompanha os dedos, como em qualquer tela de toque.
void MouseTouch::scroll() {
    const PointF now = center();
    carry_ = {carry_.x + now.x - center_.x, carry_.y + now.y - center_.y};
    center_ = now;
    const PointF whole{std::trunc(carry_.x), std::trunc(carry_.y)};
    if (whole == PointF{}) return;
    carry_ = {carry_.x - whole.x, carry_.y - whole.y};
    const cf::Owned<CGEventRef> event(CGEventCreateScrollWheelEvent2(
        source_.get(), kCGScrollEventUnitPixel, 2, static_cast<std::int32_t>(whole.y),
        static_cast<std::int32_t>(whole.x), 0));
    if (event) post_(event.get());
}

void MouseTouch::letGo() {
    if (gesture_ == Gesture::Drag) release(center());
    contacts_ = {};
    gesture_ = Gesture::None;
}

void MouseTouch::mouse(CGEventType type, PointF point) {
    const cf::Owned<CGEventRef> event(CGEventCreateMouseEvent(
        source_.get(), type, CGPointMake(point.x, point.y), kCGMouseButtonLeft));
    if (!event) return;
    // É por aqui que os programas reconhecem um clique duplo.
    if (type != kCGEventMouseMoved) {
        CGEventSetIntegerValueField(event.get(), kCGMouseEventClickState, clicks_);
    }
    post_(event.get());
}

} // namespace md
