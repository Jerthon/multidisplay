// Cada mensagem leva o objeto, o tamanho total, a operação e os argumentos, na ordem de bytes da
// máquina e em múltiplos de quatro.
#include "ei_channel.hpp"

#include <array>
#include <cerrno>
#include <cstring>
#include <string_view>
#include <type_traits>
#include <utility>

#include <sys/socket.h>

#include "md/core/clock.hpp"
#include "md/core/log.hpp"

namespace md {
namespace {

// Numeração do protocolo EI 1 (protocol.xml da libei).
namespace request {
constexpr std::uint32_t kHandshakeVersion = 0;
constexpr std::uint32_t kHandshakeFinish = 1;
constexpr std::uint32_t kHandshakeContext = 2;
constexpr std::uint32_t kHandshakeName = 3;
constexpr std::uint32_t kHandshakeInterface = 4;
constexpr std::uint32_t kSync = 0;
constexpr std::uint32_t kDisconnect = 1;
constexpr std::uint32_t kPongDone = 0;
constexpr std::uint32_t kSeatBind = 1;
constexpr std::uint32_t kDeviceStart = 1;
constexpr std::uint32_t kDeviceFrame = 3;
constexpr std::uint32_t kTouchDown = 1;
constexpr std::uint32_t kTouchMotion = 2;
constexpr std::uint32_t kTouchUp = 3;
constexpr std::uint32_t kTouchCancel = 4;
} // namespace request
namespace event {
constexpr std::uint32_t kHandshakeVersion = 0;
constexpr std::uint32_t kHandshakeConnection = 2;
constexpr std::uint32_t kDisconnected = 0;
constexpr std::uint32_t kSeat = 1;
constexpr std::uint32_t kPing = 3;
constexpr std::uint32_t kSyncDone = 0;
constexpr std::uint32_t kSeatCapability = 2;
constexpr std::uint32_t kSeatDone = 3;
constexpr std::uint32_t kSeatDevice = 4;
constexpr std::uint32_t kDeviceDestroyed = 0;
constexpr std::uint32_t kDeviceRegion = 4;
constexpr std::uint32_t kDeviceInterface = 5;
constexpr std::uint32_t kDeviceDone = 6;
constexpr std::uint32_t kDeviceResumed = 7;
constexpr std::uint32_t kDeviceRegionMapping = 12;
} // namespace event

constexpr std::uint64_t kHandshake = 0; // o único objeto que já existe quando o canal abre
constexpr std::uint32_t kSender = 2;
constexpr std::string_view kTouchscreen = "ei_touchscreen";
constexpr std::uint32_t kTouchscreenVersion = 2; // a primeira que cancela um contato

constexpr std::size_t kHeaderSize = 16;
constexpr std::size_t kSizeOffset = 8;
constexpr std::size_t kMaxMessage = 65'536; // folga enorme: a maior descreve uma região
// O ambiente derruba o canal se ler uma mensagem pela metade. Um bloco destes cabe em um só pacote
// do soquete, que ou vai inteiro ou não vai.
constexpr std::size_t kBlockSize = 4096;
// Com o ambiente congelado, só movimentos se perdem: o fim de um dedo sempre espera a vez.
constexpr std::size_t kMaxBlocks = 64;

template <class T>
T take(ByteReader& data) {
    static_assert(std::is_trivially_copyable_v<T>);
    T value{};
    const BytesView raw = data.bytes(sizeof(T));
    if (!raw.empty()) std::memcpy(&value, raw.data(), sizeof(T));
    return value;
}

std::size_t padding(std::size_t size) {
    return (4 - size % 4) % 4;
}

// O tamanho conta o zero do fim.
std::string_view takeText(ByteReader& data) {
    const auto size = take<std::uint32_t>(data);
    const BytesView raw = data.bytes(size);
    (void)data.bytes(padding(size));
    if (raw.empty()) return {};
    return {reinterpret_cast<const char*>(raw.data()), raw.size() - 1};
}

template <class T>
void put(Bytes& out, const T& value) {
    static_assert(std::is_arithmetic_v<T>);
    const auto* const raw = reinterpret_cast<const std::uint8_t*>(&value);
    out.insert(out.end(), raw, raw + sizeof(T));
}
void put(Bytes& out, std::string_view text) {
    put(out, static_cast<std::uint32_t>(text.size() + 1));
    out.insert(out.end(), text.begin(), text.end());
    out.resize(out.size() + 1 + padding(text.size() + 1));
}

} // namespace

EiChannel::EiChannel(UniqueFd socket, std::string mappingId)
    : socket_(std::move(socket)), mappingId_(std::move(mappingId)) {}

EiChannel::~EiChannel() {
    if (connection_ != 0) post(connection_, request::kDisconnect);
    send();
}

template <class... Values>
void EiChannel::post(std::uint64_t object, std::uint32_t request, const Values&... values) {
    Bytes message;
    put(message, object);
    put(message, std::uint32_t{0});
    put(message, request);
    (put(message, values), ...);
    const auto size = static_cast<std::uint32_t>(message.size());
    std::memcpy(message.data() + kSizeOffset, &size, sizeof(size));
    if (outgoing_.empty() || outgoing_.back().size() + message.size() > kBlockSize) {
        outgoing_.emplace_back();
    }
    Bytes& block = outgoing_.back();
    block.insert(block.end(), message.begin(), message.end());
}

bool EiChannel::send() {
    while (!outgoing_.empty()) {
        const Bytes& block = outgoing_.front();
        const ssize_t sent =
            ::send(socket_.get(), block.data(), block.size(), MSG_DONTWAIT | MSG_NOSIGNAL);
        if (sent < 0 && errno == EINTR) continue;
        if (sent < 0 && errno == EAGAIN) return false;
        // Qualquer outro erro aparece também na leitura, que encerra o canal.
        outgoing_.pop_front();
    }
    return true;
}

bool EiChannel::receive() {
    std::array<std::uint8_t, 4096> chunk{};
    while (true) {
        const ssize_t size = ::recv(socket_.get(), chunk.data(), chunk.size(), MSG_DONTWAIT);
        if (size < 0 && errno == EINTR) continue;
        if (size < 0 && errno == EAGAIN) return true;
        if (size > 0) incoming_.insert(incoming_.end(), chunk.begin(), chunk.begin() + size);
        if (size <= 0 || !digest()) {
            device_ = {};
            return false;
        }
    }
}

bool EiChannel::digest() {
    const BytesView all(incoming_);
    std::size_t used = 0;
    while (all.size() - used >= kHeaderSize) {
        ByteReader header(all.subspan(used, kHeaderSize));
        const auto object = take<std::uint64_t>(header);
        const auto size = take<std::uint32_t>(header);
        const auto event = take<std::uint32_t>(header);
        if (size < kHeaderSize || size > kMaxMessage) {
            log::warn("toque", "o ambiente mandou uma mensagem de {} bytes", size);
            return false;
        }
        if (all.size() - used < size) break;
        ByteReader data(all.subspan(used + kHeaderSize, size - kHeaderSize));
        if (!handle(object, event, data)) return false;
        if (!data.ok()) {
            log::warn("toque", "o ambiente mandou uma mensagem incompleta");
            return false;
        }
        used += size;
    }
    incoming_.erase(incoming_.begin(), incoming_.begin() + static_cast<std::ptrdiff_t>(used));
    return true;
}

bool EiChannel::handle(std::uint64_t object, std::uint32_t event, ByteReader& data) {
    if (object == kHandshake) {
        if (event == event::kHandshakeVersion) introduce();
        if (event == event::kHandshakeConnection) {
            serial_ = take<std::uint32_t>(data);
            connection_ = take<std::uint64_t>(data);
        }
    } else if (object == connection_) {
        if (event == event::kDisconnected) {
            (void)take<std::uint32_t>(data);
            const auto reason = take<std::uint32_t>(data);
            log::debug("toque", "o ambiente encerrou o canal: {} {}", reason, takeText(data));
            return false;
        }
        if (event == event::kSeat) seat_ = take<std::uint64_t>(data);
        if (event == event::kPing) {
            post(take<std::uint64_t>(data), request::kPongDone, std::uint64_t{0});
        }
    } else if (object <= receipt_) {
        if (event == event::kSyncDone && object > void_) answered_ = object;
    } else if (object == seat_) {
        onSeat(event, data);
    } else if (object == arriving_.id) {
        onArriving(event, data);
    } else if (object == device_.id) {
        onDevice(event, data);
    }
    return true;
}

void EiChannel::introduce() {
    post(kHandshake, request::kHandshakeVersion, std::uint32_t{1});
    post(kHandshake, request::kHandshakeContext, kSender);
    post(kHandshake, request::kHandshakeName, std::string_view("MultiDisplay"));
    constexpr std::array<std::pair<std::string_view, std::uint32_t>, 6> kInterfaces{{
        {"ei_connection", 1},
        {"ei_callback", 1},
        {"ei_pingpong", 1},
        {"ei_seat", 1},
        {"ei_device", 2}, // a primeira que diz de quem é cada região
        {kTouchscreen, kTouchscreenVersion},
    }};
    for (const auto& [name, version] : kInterfaces) {
        post(kHandshake, request::kHandshakeInterface, name, version);
    }
    post(kHandshake, request::kHandshakeFinish);
}

// Só o toque é pedido. Ponteiro e teclado ficam com a pessoa.
void EiChannel::onSeat(std::uint32_t event, ByteReader& data) {
    if (event == event::kSeatCapability) {
        const auto capability = take<std::uint64_t>(data);
        if (takeText(data) == kTouchscreen) touchCapability_ = capability;
    } else if (event == event::kSeatDone && touchCapability_ != 0) {
        post(seat_, request::kSeatBind, touchCapability_);
    } else if (event == event::kSeatDevice) {
        arriving_ = {};
        arriving_.id = take<std::uint64_t>(data);
    }
}

void EiChannel::onArriving(std::uint32_t event, ByteReader& data) {
    if (event == event::kDeviceRegionMapping) {
        arriving_.mapping = takeText(data);
    } else if (event == event::kDeviceRegion) {
        // O protocolo não prevê telas à esquerda ou acima da origem, e o sinal chega dando a volta.
        const double x = static_cast<std::int32_t>(take<std::uint32_t>(data));
        const double y = static_cast<std::int32_t>(take<std::uint32_t>(data));
        const double width = take<std::uint32_t>(data);
        const double height = take<std::uint32_t>(data);
        // As outras regiões são os monitores da pessoa.
        if (std::exchange(arriving_.mapping, {}) == mappingId_) {
            arriving_.region = RectF{x, y, width, height};
        }
    } else if (event == event::kDeviceInterface) {
        const auto id = take<std::uint64_t>(data);
        const bool touches = takeText(data) == kTouchscreen;
        if (touches && take<std::uint32_t>(data) >= kTouchscreenVersion) arriving_.touchscreen = id;
    } else if (event == event::kDeviceDone && arriving_.touchscreen != 0) {
        device_ = std::exchange(arriving_, {});
    }
}

void EiChannel::onDevice(std::uint32_t event, ByteReader& data) {
    if (event == event::kDeviceResumed) {
        serial_ = take<std::uint32_t>(data);
        device_.ready = true;
        post(device_.id, request::kDeviceStart, serial_, ++sequence_);
    } else if (event == event::kDeviceDestroyed) {
        device_ = {};
        void_ = receipt_;
        ++losses_;
    }
}

std::optional<RectF> EiChannel::region() const {
    return device_.ready ? device_.region : std::nullopt;
}

// O protocolo proíbe misturar começo, movimento e fim no mesmo quadro.
template <class... Values>
void EiChannel::touch(std::uint32_t request, const Values&... values) {
    if (!device_.ready) return;
    if (device_.framed && *device_.framed != request) frame();
    post(device_.touchscreen, request, values...);
    device_.framed = request;
}

void EiChannel::down(std::uint32_t finger, PointF position) {
    touch(request::kTouchDown, finger, static_cast<float>(position.x),
          static_cast<float>(position.y));
}

void EiChannel::motion(std::uint32_t finger, PointF position) {
    if (outgoing_.size() > kMaxBlocks) return;
    touch(request::kTouchMotion, finger, static_cast<float>(position.x),
          static_cast<float>(position.y));
}

void EiChannel::up(std::uint32_t finger) {
    touch(request::kTouchUp, finger);
}

void EiChannel::cancel(std::uint32_t finger) {
    touch(request::kTouchCancel, finger);
}

void EiChannel::frame() {
    if (!std::exchange(device_.framed, std::nullopt)) return;
    const auto now = static_cast<std::uint64_t>(SteadyClock::instance().now().count());
    post(device_.id, request::kDeviceFrame, serial_, now);
}

std::uint64_t EiChannel::ask() {
    frame();
    post(connection_, request::kSync, ++receipt_, std::uint32_t{1});
    return receipt_;
}

} // namespace md
