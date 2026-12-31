// Empacota, remonta e decide o que pedir de volta. Nada aqui abre soquete nem cifra.
#include "md/media/rtp.hpp"

#include <algorithm>
#include <limits>
#include <utility>

#include "md/media/h264.hpp"

namespace md::rtp {
namespace {

constexpr std::uint32_t kGenerationMask = 0xFFFFFF;
constexpr std::uint64_t kCaptureMask = 0xFFFFFFFFFFFF;
constexpr std::uint8_t kFrameInfoSize = 11;
constexpr std::size_t kHeldOffset = 26;
constexpr Micros kHeldUnit{100};

// Pacotes fora de ordem são comuns no Wi-Fi; só depois disto a lacuna conta como perda.
constexpr Micros kReorderTolerance{3'000};
constexpr Micros kMinNackInterval{10'000};
// Prazo para recuperar um pacote. Além dele, a imagem atrasaria mais do que um novo quadro.
constexpr Micros kRecoveryLimit{120'000};
constexpr Micros kKeyframeInterval{250'000};
// Pedir de volta mais pacotes que isto custaria mais à rede que um quadro de referência novo.
constexpr std::size_t kMaxRecoverable = 100;
// Um salto maior que isto é um fluxo reiniciado, não perda. Para trás ele precisa ser bem maior,
// porque um reenvio que demorou também chega de longe.
constexpr std::int64_t kMaxGap = 1500;
constexpr std::int64_t kMaxLag = 4096;
constexpr std::uint32_t kNoteName = 0x4D444953; // "MDIS"

} // namespace

std::int64_t unwrap(std::uint16_t sequence, std::int64_t reference) {
    if (reference < 0) return sequence;
    const auto delta = static_cast<std::int16_t>(
        static_cast<std::uint16_t>(sequence - static_cast<std::uint16_t>(reference)));
    return reference + delta;
}

bool isRtcp(BytesView data) {
    // RFC 5761: os tipos 192 a 223 no segundo byte identificam RTCP no mesmo canal.
    return data.size() >= 2 && data[1] >= 192 && data[1] <= 223;
}

std::optional<Packet> parse(BytesView data) {
    ByteReader reader(data);
    const std::uint8_t first = reader.u8();
    const std::uint8_t second = reader.u8();
    Packet packet;
    packet.sequence = reader.u16();
    packet.timestamp = reader.u32();
    packet.ssrc = reader.u32();
    if (!reader.ok() || first >> 6U != 2) return std::nullopt;
    packet.marker = (second & 0x80U) != 0;
    packet.payloadType = second & 0x7FU;
    (void)reader.bytes(static_cast<std::size_t>(first & 0x0FU) * 4);

    if ((first & 0x10U) != 0) {
        const std::uint16_t profile = reader.u16();
        ByteReader extension(reader.bytes(static_cast<std::size_t>(reader.u16()) * 4));
        while (profile == 0xBEDE && extension.remaining() > 0) {
            const std::uint8_t header = extension.u8();
            if (header == 0) continue; // preenchimento
            const std::size_t length = (header & 0x0FU) + std::size_t{1};
            ByteReader value(extension.bytes(length));
            if (header >> 4U == kFrameInfoExtension && length == kFrameInfoSize) {
                packet.generation = static_cast<std::uint32_t>(value.u8()) << 16U;
                packet.generation |= value.u16();
                packet.captureUs = static_cast<std::uint64_t>(value.u16()) << 32U;
                packet.captureUs |= value.u32();
                packet.held = value.u16() * kHeldUnit;
            }
        }
    }
    std::size_t size = reader.remaining();
    if (!reader.ok()) return std::nullopt;
    BytesView payload = reader.bytes(size);
    if ((first & 0x20U) != 0) {
        if (payload.empty() || payload.back() > payload.size()) return std::nullopt;
        size = payload.size() - payload.back();
        payload = payload.first(size);
    }
    packet.payload = payload;
    return packet;
}

Bytes Packetizer::begin(const Message& frame) {
    Bytes packet;
    packet.reserve(28 + kMaxPayload);
    ByteWriter writer(packet);
    writer.u8(0x90); // versão 2, com extensão
    writer.u8(payloadType_);
    writer.u16(sequence_++);
    writer.u32(static_cast<std::uint32_t>(frame.captureUs * (clockRate_ / 1000) / 1000));
    writer.u32(ssrc_);
    writer.u16(0xBEDE);
    writer.u16(3); // palavras de 32 bits
    writer.u8(static_cast<std::uint8_t>(kFrameInfoExtension << 4U | (kFrameInfoSize - 1U)));
    writer.u8(static_cast<std::uint8_t>((frame.generation & kGenerationMask) >> 16U));
    writer.u16(static_cast<std::uint16_t>(frame.generation));
    const std::uint64_t capture = frame.captureUs & kCaptureMask;
    writer.u16(static_cast<std::uint16_t>(capture >> 32U));
    writer.u32(static_cast<std::uint32_t>(capture));
    writer.u16(0); // a espera, que só se conhece na saída
    return packet;
}

void stampHeld(Bytes& packet, Micros held) {
    const auto units = static_cast<std::uint16_t>(
        std::clamp<Micros::rep>(held / kHeldUnit, 0, std::numeric_limits<std::uint16_t>::max()));
    packet[kHeldOffset] = static_cast<std::uint8_t>(units >> 8U);
    packet[kHeldOffset + 1] = static_cast<std::uint8_t>(units);
}

std::vector<Bytes> Packetizer::packetizeVideo(const Message& frame) {
    std::vector<Bytes> packets;
    packets.reserve(frame.payload.size() / kMaxPayload + 4);
    h264::forEachNal(frame.payload, [&](BytesView nal) {
        const std::uint8_t type = h264::nalType(nal[0]);
        // Delimitadores e preenchimento só ocupam rede.
        if (type == h264::kDelimiter || type == h264::kFiller) return;
        if (nal.size() <= kMaxPayload) {
            Bytes packet = begin(frame);
            packet.insert(packet.end(), nal.begin(), nal.end());
            packets.push_back(std::move(packet));
            return;
        }
        // FU-A: o cabeçalho original é dividido em dois bytes repetidos em cada fragmento.
        const auto indicator = static_cast<std::uint8_t>((nal[0] & 0xE0U) | h264::kFuA);
        BytesView rest = nal.subspan(1);
        bool first = true;
        while (!rest.empty()) {
            const std::size_t take = std::min(rest.size(), kMaxPayload - 2);
            const bool last = take == rest.size();
            Bytes packet = begin(frame);
            packet.push_back(indicator);
            packet.push_back(
                static_cast<std::uint8_t>((first ? 0x80U : 0U) | (last ? 0x40U : 0U) | type));
            packet.insert(packet.end(), rest.begin(),
                          rest.begin() + static_cast<std::ptrdiff_t>(take));
            packets.push_back(std::move(packet));
            rest = rest.subspan(take);
            first = false;
        }
    });
    if (!packets.empty()) packets.back()[1] |= 0x80U;
    return packets;
}

Bytes Packetizer::packetizeAudio(const Message& frame) {
    Bytes packet = begin(frame);
    packet.insert(packet.end(), frame.payload.begin(), frame.payload.end());
    return packet;
}

void History::store(const Bytes& packet) {
    const std::size_t sequence = static_cast<std::size_t>(packet[2]) << 8U | packet[3];
    packets_[sequence % kCapacity] = packet;
}

const Bytes* History::find(std::uint16_t sequence) const {
    const Bytes& packet = packets_[sequence % kCapacity];
    if (packet.size() < 4) return nullptr;
    const std::size_t stored = static_cast<std::size_t>(packet[2]) << 8U | packet[3];
    return stored == sequence ? &packet : nullptr;
}

void VideoReceiver::receive(BytesView data, Micros now) {
    const auto packet = parse(data);
    if (!packet) return;
    counters_.bytes += packet->payload.size();
    const std::int64_t sequence = unwrap(packet->sequence, highest_);

    // Só pacotes novos: um reenvio demora pelo pedido, e não pela fila.
    if (sequence > highest_) {
        queue_.add(Micros{static_cast<Micros::rep>(packet->captureUs)} + packet->held, now);
    }
    const std::int64_t jump = sequence - highest_;
    if (highest_ < 0 || jump > kMaxGap || jump < -kMaxLag) {
        // Primeiro pacote, ou o primeiro depois de um silêncio longo demais para recuperar.
        for (Bytes& entry : buffer_) entry.clear();
        missing_.clear();
        counters_.expected +=
            static_cast<std::uint64_t>(highest_ < 0 ? 1 : std::max<std::int64_t>(jump, 1));
        next_ = sequence;
        highest_ = sequence;
        frameOpen_ = false;
        skipToMarker_ = false;
        waitingKeyframe_ = true;
    } else if (sequence < next_) {
        return; // atrasado ou repetido
    } else {
        trackSequence(sequence, now);
    }
    slot(sequence).assign(data.begin(), data.end());
    drain(now);
    tick(now);
}

ReceiveCounters VideoReceiver::counters(Micros now) const {
    ReceiveCounters counters = counters_;
    counters.queueDelay = queue_.current(now);
    return counters;
}

void VideoReceiver::trackSequence(std::int64_t sequence, Micros now) {
    if (const auto found = missing_.find(sequence); found != missing_.end()) {
        // Conta do primeiro pedido. Se ele se perdeu, a espera medida é maior que a real, o que só
        // torna os próximos pedidos mais pacientes. A fila entra à parte, porque some depois.
        if (found->second.nacks > 0) {
            const Micros trip = now - found->second.firstNack - queue_.current(now);
            rtt_ += (std::max(trip, Micros{0}) - rtt_) / 4;
        }
        missing_.erase(found);
    }
    for (std::int64_t gap = highest_ + 1; gap < sequence; ++gap) {
        missing_.emplace(gap, Missing{.since = now});
        slot(gap).clear();
    }
    if (sequence > highest_) {
        counters_.expected += static_cast<std::uint64_t>(sequence - highest_);
        highest_ = sequence;
    }
}

void VideoReceiver::drain(Micros now) {
    while (next_ <= highest_) {
        if (missing_.contains(next_)) return;
        const auto packet = parse(slot(next_));
        ++next_;
        if (packet) consume(*packet);
    }
    // Em uma rede lenta, uma referência grande leva mais que o intervalo entre pedidos. Repetir o
    // pedido enquanto ela chega só faria vir outra atrás.
    const bool arriving = frameOpen_ && referenceOpen_ && !frameBroken_;
    if (waitingKeyframe_ && !arriving) askKeyframe(now);
}

void VideoReceiver::consume(const Packet& packet) {
    if (skipToMarker_) {
        skipToMarker_ = !packet.marker;
        return;
    }
    // Mudança de instante sem marcador: o fim do quadro anterior se perdeu.
    if (frameOpen_ && packet.timestamp != frameTimestamp_) {
        frameBroken_ = true;
        finishFrame();
    }
    if (!frameOpen_) {
        frameOpen_ = true;
        frameBroken_ = false;
        fragmentOpen_ = false;
        referenceOpen_ = false;
        frameTimestamp_ = packet.timestamp;
        frame_ = Message{};
        frame_.stream = stream_;
        frame_.generation = packet.generation;
        frame_.captureUs = packet.captureUs;
    }
    const BytesView payload = packet.payload;
    if (!payload.empty() && !frameBroken_) {
        const std::uint8_t type = h264::nalType(payload[0]);
        if (type == h264::kFuA) {
            if (payload.size() < 3) {
                frameBroken_ = true;
            } else {
                const bool start = (payload[1] & 0x80U) != 0;
                if (start) {
                    const std::array<std::uint8_t, 1> header{static_cast<std::uint8_t>(
                        (payload[0] & 0xE0U) | h264::nalType(payload[1]))};
                    h264::appendNal(frame_.payload, header);
                    fragmentOpen_ = true;
                } else if (!fragmentOpen_) {
                    frameBroken_ = true;
                }
                frame_.payload.insert(frame_.payload.end(), payload.begin() + 2, payload.end());
                if ((payload[1] & 0x40U) != 0) fragmentOpen_ = false;
            }
        } else if (type == h264::kStapA) {
            ByteReader reader(payload.subspan(1));
            while (reader.ok() && reader.remaining() > 0) {
                const BytesView nal = reader.bytes(reader.u16());
                if (!nal.empty()) h264::appendNal(frame_.payload, nal);
            }
            if (!reader.ok()) frameBroken_ = true;
        } else if (type >= 1 && type <= 23) {
            if (type == h264::kSps) referenceOpen_ = true;
            h264::appendNal(frame_.payload, payload);
        } else {
            frameBroken_ = true;
        }
        if (frame_.payload.size() > mux::maxMessageSize(stream_)) frameBroken_ = true;
    }
    if (packet.marker) finishFrame();
}

// Depois de um quadro incompleto, tudo sai borrado até o próximo de referência: nada é entregue.
void VideoReceiver::finishFrame() {
    const bool usable = !frameBroken_ && !fragmentOpen_ && !frame_.payload.empty();
    frameOpen_ = false;
    frameBroken_ = false;
    fragmentOpen_ = false;
    if (!usable) {
        waitingKeyframe_ = true;
        return;
    }
    frame_.keyframe = h264::isKeyframe(frame_.payload);
    if (waitingKeyframe_ && !h264::startsSequence(frame_.payload)) return;
    waitingKeyframe_ = false;
    frame_.sequence = frameNumber_++;
    hooks_.frame(std::move(frame_));
    frame_ = Message{};
}

void VideoReceiver::tick(Micros now) {
    // Um reenvio entra no fim da mesma fila. Desistir ou repetir antes de ela andar só a
    // aumentaria.
    const Micros queue = queue_.current(now);
    if (missing_.size() > kMaxRecoverable) {
        giveUp(now, Micros{0});
    } else if (!missing_.empty() && now - missing_.begin()->second.since > kRecoveryLimit + queue) {
        giveUp(now, kRecoveryLimit);
    }
    std::vector<std::uint16_t> wanted;
    const Micros interval = std::max(kMinNackInterval, rtt_ + rtt_ / 2) + queue;
    for (auto& [sequence, state] : missing_) {
        const bool due = state.nacks == 0 ? now - state.since >= kReorderTolerance
                                          : now - state.lastNack >= interval;
        if (!due) continue;
        if (state.nacks == 0) {
            ++counters_.lost;
            state.firstNack = now;
        }
        ++state.nacks;
        state.lastNack = now;
        wanted.push_back(static_cast<std::uint16_t>(sequence));
    }
    if (!wanted.empty()) hooks_.nack(wanted);
}

void VideoReceiver::giveUp(Micros now, Micros age) {
    // Salta de uma vez todas as lacunas que um reenvio já não resolveria e recomeça no próximo
    // quadro de referência.
    while (!missing_.empty() && now - missing_.begin()->second.since >= age) {
        if (missing_.begin()->second.nacks == 0) ++counters_.lost;
        next_ = std::max(next_, missing_.begin()->first + 1);
        missing_.erase(missing_.begin());
    }
    frameOpen_ = false;
    skipToMarker_ = true;
    waitingKeyframe_ = true;
    askKeyframe(now);
    drain(now);
}

void VideoReceiver::askKeyframe(Micros now) {
    if (now - lastKeyframeRequest_ < kKeyframeInterval) return;
    lastKeyframeRequest_ = now;
    hooks_.requestKeyframe();
}

Bytes buildNack(std::uint32_t senderSsrc, std::uint32_t mediaSsrc,
                std::span<const std::uint16_t> sequences) {
    // Cada par cobre uma sequência e as dezesseis seguintes, em um mapa de bits.
    std::vector<std::pair<std::uint16_t, std::uint16_t>> parts;
    for (const std::uint16_t sequence : sequences) {
        if (!parts.empty()) {
            const auto distance = static_cast<std::uint16_t>(sequence - parts.back().first);
            if (distance >= 1 && distance <= 16) {
                parts.back().second |= static_cast<std::uint16_t>(1U << (distance - 1U));
                continue;
            }
        }
        if (parts.size() == 64) break;
        parts.emplace_back(sequence, 0);
    }
    Bytes out;
    ByteWriter writer(out);
    writer.u8(0x81); // versão 2, formato 1: NACK genérico
    writer.u8(205);
    writer.u16(static_cast<std::uint16_t>(2 + parts.size()));
    writer.u32(senderSsrc);
    writer.u32(mediaSsrc);
    for (const auto& [base, mask] : parts) {
        writer.u16(base);
        writer.u16(mask);
    }
    return out;
}

Bytes buildPli(std::uint32_t senderSsrc, std::uint32_t mediaSsrc) {
    Bytes out;
    ByteWriter writer(out);
    writer.u8(0x81); // versão 2, formato 1: indicação de perda de imagem
    writer.u8(206);
    writer.u16(2);
    writer.u32(senderSsrc);
    writer.u32(mediaSsrc);
    return out;
}

Bytes buildNote(std::uint32_t senderSsrc, BytesView message) {
    // O RTCP conta em palavras de quatro bytes. Espaços no fim não mudam um JSON.
    const std::size_t padded = (message.size() + 3) / 4 * 4;
    Bytes out;
    ByteWriter writer(out);
    writer.u8(0x80); // versão 2, subtipo 0
    writer.u8(204);
    writer.u16(static_cast<std::uint16_t>(2 + padded / 4));
    writer.u32(senderSsrc);
    writer.u32(kNoteName);
    writer.bytes(message);
    out.resize(out.size() + padded - message.size(), ' ');
    return out;
}

Feedback parseFeedback(BytesView compound) {
    Feedback feedback;
    ByteReader reader(compound);
    while (reader.remaining() >= 4) {
        const std::uint8_t first = reader.u8();
        const std::uint8_t type = reader.u8();
        ByteReader body(reader.bytes(static_cast<std::size_t>(reader.u16()) * 4));
        if (!reader.ok() || first >> 6U != 2) break;
        const std::uint8_t format = first & 0x1FU;
        (void)body.u32();
        const std::uint32_t subject = body.u32(); // fluxo pedido ou nome da mensagem
        if (type == 206 && format == 1 && body.ok()) feedback.keyframe = true;
        if (type == 204 && subject == kNoteName) feedback.note = body.bytes(body.remaining());
        while (type == 205 && format == 1 && body.remaining() >= 4) {
            const std::uint16_t base = body.u16();
            const std::uint16_t mask = body.u16();
            feedback.nacks.push_back(base);
            for (unsigned bit = 0; bit < 16; ++bit) {
                if ((mask >> bit & 1U) != 0) {
                    feedback.nacks.push_back(static_cast<std::uint16_t>(base + bit + 1));
                }
            }
        }
    }
    return feedback;
}

} // namespace md::rtp
