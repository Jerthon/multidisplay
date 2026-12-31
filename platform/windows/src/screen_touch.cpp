#include "screen_touch.hpp"

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

#include "md/core/log.hpp"
#include "md/core/viewport.hpp"

namespace md::win {
namespace {

// O Windows solta por conta própria um dedo que fica algum tempo sem dar notícia, mesmo parado.
constexpr Millis kRefresh{50};
// Metade da largura de um dedo, em pixels.
constexpr LONG kFinger = 2;

constexpr POINTER_FLAGS kPressed = POINTER_FLAG_INRANGE | POINTER_FLAG_INCONTACT;

} // namespace

std::unique_ptr<ScreenTouch> ScreenTouch::open() {
    const HSYNTHETICPOINTERDEVICE device =
        ::CreateSyntheticPointerDevice(PT_TOUCH, kMaxContacts, POINTER_FEEDBACK_DEFAULT);
    if (device == nullptr) {
        log::warn("toque", "o Windows não oferece toque virtual ({})", ::GetLastError());
        return nullptr;
    }
    return std::unique_ptr<ScreenTouch>(new ScreenTouch(device));
}

ScreenTouch::ScreenTouch(HSYNTHETICPOINTERDEVICE device)
    : device_(device), thread_([this] { keepAlive(); }) {}

ScreenTouch::~ScreenTouch() {
    {
        const std::lock_guard lock(mutex_);
        cancelAll();
        stopping_ = true;
    }
    changed_.notify_all();
    thread_.join();
    ::DestroySyntheticPointerDevice(device_);
}

void ScreenTouch::follow(std::wstring device, std::optional<Size> panel) {
    const std::lock_guard lock(mutex_);
    screen_ = std::move(device);
    panel_ = panel;
}

void ScreenTouch::hold(Change change, bool ongoing) {
    const std::lock_guard lock(mutex_);
    if (ongoing) cancelAll();
    (change == Change::Picture ? picture_ : placement_) = ongoing;
}

bool ScreenTouch::ready(TouchPhase next) const {
    const std::lock_guard lock(mutex_);
    return next != TouchPhase::Down || !held();
}

void ScreenTouch::down(std::uint8_t id, PointF position) {
    const std::lock_guard lock(mutex_);
    if (!pressed()) {
        // A pessoa pode ter mudado a tela de lugar desde o último toque. Durante um, ela não muda.
        DEVMODEW mode{};
        mode.dmSize = sizeof mode;
        if (::EnumDisplaySettingsExW(screen_.c_str(), ENUM_CURRENT_SETTINGS, &mode, 0) == 0) return;
        // O toque virtual conta a partir do canto da área de trabalho, que fica em coordenadas
        // negativas quando há uma tela à esquerda do monitor principal ou acima dele.
        visible_ = {static_cast<double>(mode.dmPosition.x - ::GetSystemMetrics(SM_XVIRTUALSCREEN)),
                    static_cast<double>(mode.dmPosition.y - ::GetSystemMetrics(SM_YVIRTUALSCREEN)),
                    static_cast<double>(mode.dmPelsWidth), static_cast<double>(mode.dmPelsHeight)};
        area_ = panel_ ? regionAround(visible_, *panel_) : visible_;
    }
    Contact& contact = contacts_[id];
    if (place(contact, position)) contact.flags = POINTER_FLAG_DOWN | kPressed;
}

void ScreenTouch::move(std::uint8_t id, PointF position) {
    const std::lock_guard lock(mutex_);
    Contact& contact = contacts_[id];
    if (contact.flags != POINTER_FLAG_NONE) place(contact, position);
}

void ScreenTouch::lift(std::uint8_t id, bool cancelled) {
    const std::lock_guard lock(mutex_);
    Contact& contact = contacts_[id];
    if (contact.flags == POINTER_FLAG_NONE) return;
    contact.flags = POINTER_FLAG_UP | (cancelled ? POINTER_FLAG_CANCELED : POINTER_FLAG_NONE);
}

void ScreenTouch::frame() {
    {
        const std::lock_guard lock(mutex_);
        inject();
    }
    changed_.notify_all();
}

bool ScreenTouch::place(Contact& contact, PointF position) const {
    const auto point = toOutput(position, area_);
    if (!point || !visible_.contains(*point)) return false;
    contact.at = {static_cast<LONG>(std::floor(point->x)), static_cast<LONG>(std::floor(point->y))};
    return true;
}

bool ScreenTouch::pressed() const {
    return std::ranges::any_of(
        contacts_, [](const Contact& contact) { return contact.flags != POINTER_FLAG_NONE; });
}

// Cada aviso leva todos os dedos: o Windows dá como solto o que faltar.
void ScreenTouch::inject() {
    std::vector<POINTER_TYPE_INFO> pointers;
    for (std::size_t id = 0; id < contacts_.size(); ++id) {
        const Contact& contact = contacts_[id];
        if (contact.flags == POINTER_FLAG_NONE) continue;
        POINTER_TYPE_INFO& pointer = pointers.emplace_back();
        pointer.type = PT_TOUCH;
        POINTER_TOUCH_INFO& touch = pointer.touchInfo;
        touch.pointerInfo.pointerType = PT_TOUCH;
        touch.pointerInfo.pointerId = static_cast<UINT32>(id);
        touch.pointerInfo.pointerFlags = contact.flags;
        touch.pointerInfo.ptPixelLocation = contact.at;
        touch.touchMask = TOUCH_MASK_CONTACTAREA;
        touch.rcContact = {contact.at.x - kFinger, contact.at.y - kFinger, contact.at.x + kFinger,
                           contact.at.y + kFinger};
    }
    if (pointers.empty()) return;
    const bool accepted = ::InjectSyntheticPointerInput(device_, pointers.data(),
                                                        static_cast<UINT32>(pointers.size())) != 0;
    if (!accepted) log::debug("toque", "o Windows recusou o toque ({})", ::GetLastError());
    for (Contact& contact : contacts_) {
        if (contact.flags == POINTER_FLAG_NONE) continue;
        // Recusado, como diante de uma tela de senha, o gesto inteiro acabou.
        const bool stays = accepted && (contact.flags & POINTER_FLAG_UP) == 0;
        contact.flags = stays ? POINTER_FLAG_UPDATE | kPressed : POINTER_FLAG_NONE;
    }
}

void ScreenTouch::cancelAll() {
    for (Contact& contact : contacts_) {
        if (contact.flags != POINTER_FLAG_NONE) {
            contact.flags = POINTER_FLAG_UP | POINTER_FLAG_CANCELED;
        }
    }
    inject();
}

void ScreenTouch::keepAlive() {
    std::unique_lock lock(mutex_);
    while (!stopping_) {
        if (!pressed()) {
            changed_.wait(lock);
        } else if (changed_.wait_for(lock, kRefresh) == std::cv_status::timeout) {
            inject();
        }
    }
}

} // namespace md::win
