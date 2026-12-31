#include "md/usb/accessory.hpp"

#include <algorithm>
#include <array>
#include <string_view>
#include <utility>

namespace md {
namespace {

// Pedidos definidos pelo Android Open Accessory.
constexpr std::uint8_t kGetProtocol = 51;
constexpr std::uint8_t kSendString = 52;
constexpr std::uint8_t kStart = 53;

// Fabricante, modelo, descrição, versão, endereço e número de série. O aplicativo Android filtra
// pelos dois primeiros. O número de série real do computador não é informado.
constexpr std::array<std::string_view, 6> kIdentity{
    "MultiDisplay", "MultiDisplay Host", "Segunda tela por USB", "1.0", "", "0"};

// Fabricantes cujos produtos USB são quase só celulares e tablets. Esta lista e a seguinte precisam
// ser as mesmas da regra do udev, ou o programa veria um aparelho que o sistema não deixa abrir.
constexpr std::array<std::uint16_t, 16> kPhoneMakers{0x18d1, 0x04e8, 0x22b8, 0x2717, 0x22d9, 0x2a70,
                                                     0x12d1, 0x0fce, 0x1004, 0x0bb4, 0x19d2, 0x1bbb,
                                                     0x2d95, 0x2e04, 0x0e8d, 0x339b};

// Som, modem, teclado, impressora, disco, hub, câmera e rede sem fio. Pedidos estranhos poderiam
// atrapalhar esses periféricos.
constexpr std::array<std::uint8_t, 8> kOtherKinds{0x01, 0x02, 0x03, 0x07, 0x08, 0x09, 0x0e, 0xe0};

// Fatia de espera: limita a demora para notar close() e prazos.
constexpr Millis kSlice{200};

} // namespace

PhoneEvidence phoneEvidence(std::uint16_t vendor, std::span<const UsbFace> faces) {
    constexpr UsbFace kFiles{0x06, 0x01, 0x01};
    constexpr UsbFace kDebugging{0xff, 0x42, 0x01};
    if (std::ranges::any_of(
            faces, [&](const UsbFace& face) { return face == kFiles || face == kDebugging; })) {
        return PhoneEvidence::Certain;
    }
    const bool other =
        std::ranges::find_first_of(faces, kOtherKinds, {}, &UsbFace::kind) != faces.end();
    const bool maker = std::ranges::find(kPhoneMakers, vendor) != kPhoneMakers.end();
    return maker && !other && !faces.empty() ? PhoneEvidence::Maker : PhoneEvidence::None;
}

SwitchResult requestAccessory(UsbPort& port) {
    std::array<std::uint8_t, 2> version{};
    const int size = port.controlIn(kGetProtocol, version);
    if (size == UsbPort::kGone) return SwitchResult::Failed;
    if (size != 2 || (version[0] | version[1]) == 0) return SwitchResult::Unsupported;
    for (std::size_t i = 0; i < kIdentity.size(); ++i) {
        // O protocolo exige o terminador nulo.
        Bytes text(kIdentity[i].begin(), kIdentity[i].end());
        text.push_back(0);
        if (port.controlOut(kSendString, static_cast<std::uint16_t>(i), text) < 0) {
            return SwitchResult::Failed;
        }
    }
    return port.controlOut(kStart, 0, {}) < 0 ? SwitchResult::Failed : SwitchResult::Switched;
}

UsbChannel::UsbChannel(std::unique_ptr<UsbPort> port, Micros patience)
    : port_(std::move(port)), patience_(patience), buffer_(kTransfer) {}
UsbChannel::~UsbChannel() = default;

bool UsbChannel::waitData(Micros limit) {
    return begin_ != end_ || fill(limit);
}

// Espera em fatias, para notar o fechamento e o prazo. Um erro de leitura é cabo retirado.
bool UsbChannel::fill(std::optional<Micros> deadline) {
    while (!closed_) {
        const int size = port_->bulkIn(buffer_, kSlice);
        if (size > 0) {
            begin_ = 0;
            end_ = static_cast<std::size_t>(size);
            return true;
        }
        if (size < 0) {
            lost_ = true;
            closed_ = true;
        } else if (deadline && SteadyClock::instance().now() >= *deadline) {
            break;
        }
    }
    return false;
}

std::size_t UsbChannel::read(std::span<std::uint8_t> out) {
    if (begin_ == end_) {
        const Micros::rep limit = readDeadline_;
        if (!fill(limit != 0 ? std::optional(Micros{limit}) : std::nullopt)) return 0;
    }
    const std::size_t size = std::min(out.size(), end_ - begin_);
    std::copy_n(buffer_.begin() + static_cast<std::ptrdiff_t>(begin_), size, out.begin());
    begin_ += size;
    return size;
}

bool UsbChannel::write(BytesView data) {
    const std::lock_guard lock(writing_);
    Micros limit = SteadyClock::instance().now() + patience_;
    while (!data.empty()) {
        std::size_t size = std::min(data.size(), kTransfer);
        // Só um pacote curto encerra a leitura do outro lado; um múltiplo exato ficaria retido lá.
        if (size > 1 && size % port_->maxPacket() == 0) --size;
        BytesView chunk = data.first(size);
        while (!chunk.empty()) {
            if (closed_) return false;
            const int sent = port_->bulkOut(chunk, kSlice);
            const Micros now = SteadyClock::instance().now();
            if (sent < 0 || (sent == 0 && now >= limit)) {
                lost_ = true;
                closed_ = true;
                return false;
            }
            if (sent > 0) limit = now + patience_;
            chunk = chunk.subspan(static_cast<std::size_t>(sent));
        }
        data = data.subspan(size);
    }
    return true;
}

void UsbChannel::setReadDeadline(std::optional<Micros> deadline) {
    readDeadline_ = deadline ? deadline->count() : 0;
}

} // namespace md
