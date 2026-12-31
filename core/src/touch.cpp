#include "md/core/touch.hpp"

#include <algorithm>
#include <cmath>

namespace md {
namespace {

constexpr std::uint8_t kTouchFormat = 1;
constexpr double kFullScale = 65535.0;
// Muito além do que dez dedos produzem em uma pausa da rede; só contém um aparelho hostil.
constexpr std::size_t kMaxWaiting = 256;
// De quanto em quanto tempo perguntar se o sistema já pode receber o próximo toque.
constexpr Micros kRetry{5'000};

std::uint16_t quantize(double value) {
    return static_cast<std::uint16_t>(std::lround(std::clamp(value, 0.0, 1.0) * kFullScale));
}

} // namespace

bool TouchFrame::droppable() const {
    return std::ranges::all_of(
        contacts, [](const TouchContact& contact) { return contact.phase == TouchPhase::Move; });
}

// Binário de tamanho fixo: sai a cada movimento do dedo e precisa caber folgado em um pacote.
Bytes encodeTouch(const TouchFrame& frame) {
    Bytes out;
    out.reserve(18 + frame.contacts.size() * 8);
    ByteWriter writer(out);
    writer.u8(kTouchFormat);
    writer.u8(static_cast<std::uint8_t>(frame.contacts.size()));
    writer.u32(frame.layout);
    writer.u32(frame.sequence);
    writer.u64(frame.timestampUs);
    for (const TouchContact& contact : frame.contacts) {
        writer.u8(contact.id);
        writer.u8(static_cast<std::uint8_t>(contact.phase));
        writer.u16(contact.epoch);
        writer.u16(contact.x);
        writer.u16(contact.y);
    }
    return out;
}

// Só aceita o pacote exato. Byte sobrando ou faltando já é motivo para recusar tudo.
std::optional<TouchFrame> decodeTouch(BytesView data) {
    ByteReader reader(data);
    const std::uint8_t format = reader.u8();
    const std::uint8_t count = reader.u8();
    if (!reader.ok() || format != kTouchFormat || count == 0 || count > kMaxContacts) {
        return std::nullopt;
    }
    TouchFrame frame;
    frame.layout = reader.u32();
    frame.sequence = reader.u32();
    frame.timestampUs = reader.u64();
    frame.contacts.reserve(count);
    for (std::uint8_t i = 0; i < count; ++i) {
        TouchContact contact;
        contact.id = reader.u8();
        const std::uint8_t phase = reader.u8();
        contact.epoch = reader.u16();
        contact.x = reader.u16();
        contact.y = reader.u16();
        if (contact.id >= kMaxContacts || phase > static_cast<std::uint8_t>(TouchPhase::Cancel)) {
            return std::nullopt;
        }
        contact.phase = static_cast<TouchPhase>(phase);
        frame.contacts.push_back(contact);
    }
    if (!reader.ok() || reader.remaining() != 0) return std::nullopt;
    return frame;
}

void TouchEncoder::setLayout(std::uint32_t layout, const Viewport& viewport) {
    layout_ = layout;
    viewport_ = viewport;
    for (Slot& slot : slots_) slot.active = false;
}

TouchEncoder::Slot* TouchEncoder::findSlot(std::int32_t pointerId) {
    const auto found = std::ranges::find_if(slots_, [pointerId](const Slot& slot) {
        return slot.active && slot.pointerId == pointerId;
    });
    return found == slots_.end() ? nullptr : &*found;
}

TouchContact TouchEncoder::contactOf(const Slot& slot, TouchPhase phase) const {
    const auto id = static_cast<std::uint8_t>(&slot - slots_.data());
    return {id, phase, slot.epoch, slot.x, slot.y};
}

std::optional<TouchFrame> TouchEncoder::encode(std::span<const TouchSample> samples,
                                               std::uint64_t timestampUs) {
    TouchFrame frame;
    for (const TouchSample& sample : samples) {
        if (frame.contacts.size() == kMaxContacts) break;
        const auto content = viewport_.toContent(sample.position);
        Slot* slot = findSlot(sample.pointerId);

        if (sample.phase == TouchPhase::Down) {
            // Contato iniciado nas margens ou nos controles locais nunca vai para o PC.
            if (!content || slot != nullptr) continue;
            const auto free = std::ranges::find_if(slots_, [](const Slot& s) { return !s.active; });
            if (free == slots_.end()) continue;
            slot = &*free;
            slot->active = true;
            slot->pointerId = sample.pointerId;
            ++slot->epoch;
            slot->x = quantize(content->x);
            slot->y = quantize(content->y);
            frame.contacts.push_back(contactOf(*slot, TouchPhase::Down));
            continue;
        }
        if (slot == nullptr) continue;

        if (sample.phase == TouchPhase::Cancel || (sample.phase == TouchPhase::Move && !content)) {
            // O dedo saiu da imagem: cancela em vez de prender o contato na borda.
            slot->active = false;
            frame.contacts.push_back(contactOf(*slot, TouchPhase::Cancel));
            continue;
        }
        if (content) {
            const std::uint16_t x = quantize(content->x);
            const std::uint16_t y = quantize(content->y);
            if (sample.phase == TouchPhase::Move && x == slot->x && y == slot->y) continue;
            slot->x = x;
            slot->y = y;
        }
        if (sample.phase == TouchPhase::Up) slot->active = false;
        frame.contacts.push_back(contactOf(*slot, sample.phase));
    }
    if (frame.contacts.empty()) return std::nullopt;
    frame.layout = layout_;
    frame.sequence = ++sequence_;
    frame.timestampUs = timestampUs;
    return frame;
}

// Nenhum dedo pode continuar apertado no computador depois que este lado para de acompanhá-lo.
std::optional<TouchFrame> TouchEncoder::cancelAll(std::uint64_t timestampUs) {
    TouchFrame frame;
    for (Slot& slot : slots_) {
        if (!slot.active) continue;
        slot.active = false;
        frame.contacts.push_back(contactOf(slot, TouchPhase::Cancel));
    }
    if (frame.contacts.empty()) return std::nullopt;
    frame.layout = layout_;
    frame.sequence = ++sequence_;
    frame.timestampUs = timestampUs;
    return frame;
}

void TouchReceiver::setLayout(std::uint32_t layout) {
    if (layout == layout_) return;
    cancelAll();
    layout_ = layout;
}

void TouchReceiver::setEnabled(bool enabled) {
    if (!enabled) cancelAll();
    enabled_ = enabled;
}

void TouchReceiver::cancelAll() {
    waiting_.clear();
    bool any = false;
    for (std::size_t id = 0; id < contacts_.size(); ++id) {
        if (!contacts_[id].active) continue;
        contacts_[id].active = false;
        injector_.cancel(static_cast<std::uint8_t>(id));
        any = true;
    }
    if (any) injector_.frame();
}

bool TouchReceiver::receive(BytesView data, Micros now) {
    auto frame = decodeTouch(data);
    if (!frame) return false;
    if (!enabled_ || frame->layout != layout_) return true;
    if (waiting_.size() == kMaxWaiting) cancelAll();
    waiting_.push_back(std::move(*frame));
    deliver(now);
    return true;
}

std::optional<Micros> TouchReceiver::deliver(Micros now) {
    while (!waiting_.empty()) {
        if (!accepted(waiting_.front())) return now + kRetry;
        inject(waiting_.front());
        waiting_.pop_front();
    }
    return std::nullopt;
}

bool TouchReceiver::accepted(const TouchFrame& frame) const {
    return std::ranges::all_of(frame.contacts, [this](const TouchContact& contact) {
        if (contact.phase == TouchPhase::Move) return true;
        // O fim de um dedo que já saiu é ignorado adiante, e não faz ninguém esperar.
        const bool matters = contact.phase == TouchPhase::Down || contacts_[contact.id].active;
        return !matters || injector_.ready(contact.phase);
    });
}

void TouchReceiver::inject(const TouchFrame& frame) {
    bool changed = false;
    for (const TouchContact& contact : frame.contacts) {
        changed = apply(contact, frame.sequence) || changed;
    }
    if (changed) {
        injector_.frame();
        ++delivered_;
    }
}

bool TouchReceiver::apply(const TouchContact& contact, std::uint32_t sequence) {
    Contact& state = contacts_[contact.id];
    const PointF position{contact.x / kFullScale, contact.y / kFullScale};

    if (contact.phase == TouchPhase::Down) {
        // Um novo início com o anterior aberto indica perda do fim: encerra antes de recomeçar.
        if (state.active) injector_.cancel(contact.id);
        state = {true, contact.epoch, sequence, contact.x, contact.y};
        injector_.down(contact.id, position);
        return true;
    }
    if (!state.active || contact.epoch != state.epoch) return false;

    switch (contact.phase) {
    case TouchPhase::Move:
        // Diferença com sinal: continua correta quando o contador dá a volta.
        if (static_cast<std::int32_t>(sequence - state.lastSequence) <= 0) return false;
        state.lastSequence = sequence;
        state.x = contact.x;
        state.y = contact.y;
        injector_.move(contact.id, position);
        return true;
    case TouchPhase::Up:
        // O último movimento pode ter se perdido; o fim confiável corrige a posição final.
        if (contact.x != state.x || contact.y != state.y) injector_.move(contact.id, position);
        state.active = false;
        injector_.up(contact.id);
        return true;
    case TouchPhase::Cancel:
        state.active = false;
        injector_.cancel(contact.id);
        return true;
    case TouchPhase::Down: break;
    }
    return false;
}

std::size_t TouchReceiver::activeContacts() const {
    return static_cast<std::size_t>(
        std::ranges::count_if(contacts_, [](const Contact& contact) { return contact.active; }));
}

} // namespace md
