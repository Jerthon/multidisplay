#include "md/core/mux.hpp"

#include <algorithm>
#include <cstring>
#include <utility>

namespace md {
namespace {

// Ordem de saída: cancelar um toque ou calar um microfone vale mais do que qualquer imagem.
constexpr std::array<StreamId, kStreamCount> kPriority{StreamId::Control,    StreamId::Touch,
                                                       StreamId::Microphone, StreamId::Playback,
                                                       StreamId::Screen,     StreamId::Camera};

constexpr std::size_t kMaxControlQueue = 256;
constexpr std::size_t kMaxTouchQueue = 512;
constexpr std::size_t kTouchPressure = 32;
// Áudio atrasado além disto já perdeu a vez de tocar no outro lado.
constexpr Micros kAudioDeadline{120'000};
// Vídeo parado além disto é irrecuperável: melhor recomeçar de um quadro de referência.
constexpr Micros kVideoDeadline{250'000};

void writeHeader(ByteWriter& writer, const Message& message, std::uint8_t flags,
                 std::uint32_t fragmentSize) {
    writer.u8(static_cast<std::uint8_t>(kProtocolVersion));
    writer.u8(static_cast<std::uint8_t>(message.stream));
    writer.u8(flags);
    writer.u8(0);
    writer.u32(message.generation);
    writer.u32(message.sequence);
    writer.u64(message.captureUs);
    writer.u32(fragmentSize);
    writer.u32(static_cast<std::uint32_t>(message.payload.size()));
}

} // namespace

// Confere cada limite antes de reservar memória: o cabeçalho vem de fora.
std::optional<FrameDecoder::Header> FrameDecoder::parse(BytesView raw) {
    ByteReader reader(raw);
    Header header;
    const std::uint8_t version = reader.u8();
    const std::uint8_t stream = reader.u8();
    header.flags = reader.u8();
    const std::uint8_t reserved = reader.u8();
    header.generation = reader.u32();
    header.sequence = reader.u32();
    header.captureUs = reader.u64();
    header.fragmentSize = reader.u32();
    header.messageSize = reader.u32();

    if (!reader.ok() || version != kProtocolVersion || stream >= kStreamCount || reserved != 0 ||
        (header.flags & ~mux::kKnownFlags) != 0) {
        return std::nullopt;
    }
    header.stream = static_cast<StreamId>(stream);
    if (header.fragmentSize > mux::kMaxFragment || header.captureUs > kMaxTimestampUs ||
        header.messageSize > mux::maxMessageSize(header.stream) ||
        header.fragmentSize > header.messageSize) {
        return std::nullopt;
    }
    return header;
}

bool FrameDecoder::begin(const Header& header) {
    Assembly& assembly = assemblies_[index(header.stream)];

    if ((header.flags & mux::kAbort) != 0) {
        assembly.active = false;
        assembly.message.payload.clear();
        return header.flags == mux::kAbort && header.fragmentSize == 0;
    }

    if ((header.flags & mux::kStart) != 0) {
        // Lacunas são descartes de quem envia; repetir ou voltar atrás nunca é legítimo.
        const bool forward =
            !assembly.last || static_cast<std::int32_t>(header.sequence - *assembly.last) > 0;
        if (assembly.active || !forward) return false;
        assembly.active = true;
        assembly.last = header.sequence;
        assembly.expected = header.messageSize;
        assembly.message.stream = header.stream;
        assembly.message.generation = header.generation;
        assembly.message.sequence = header.sequence;
        assembly.message.captureUs = header.captureUs;
        assembly.message.keyframe = (header.flags & mux::kKeyframe) != 0;
        assembly.message.payload.clear();
        assembly.message.payload.reserve(header.messageSize);
        return true;
    }

    // Continuação: precisa casar exatamente com a mensagem em aberto daquele fluxo.
    return assembly.active && assembly.message.sequence == header.sequence &&
           assembly.message.generation == header.generation &&
           assembly.expected == header.messageSize && header.fragmentSize > 0 &&
           header.fragmentSize <= assembly.expected - assembly.message.payload.size();
}

// A marca de fim e o tamanho anunciado precisam concordar. Se não, o fluxo saiu do protocolo.
bool FrameDecoder::finishFragment(const Handler& handler) {
    const Header header = *current_;
    current_.reset();
    if ((header.flags & mux::kAbort) != 0) return true;

    Assembly& assembly = assemblies_[index(header.stream)];
    const bool complete = assembly.message.payload.size() == assembly.expected;
    if (((header.flags & mux::kEnd) != 0) != complete) return false;
    if (complete) {
        assembly.active = false;
        Message message = std::move(assembly.message);
        assembly.message = Message{};
        handler(std::move(message));
    }
    return true;
}

// O canal entrega bytes, e não mensagens: cabeçalho e conteúdo podem chegar em pedaços.
bool FrameDecoder::feed(BytesView data, const Handler& handler) {
    while (true) {
        if (!current_) {
            const std::size_t take = std::min(data.size(), mux::kHeaderSize - headerFill_);
            if (take > 0) std::memcpy(headerBytes_.data() + headerFill_, data.data(), take);
            headerFill_ += take;
            data = data.subspan(take);
            if (headerFill_ < mux::kHeaderSize) return true;

            headerFill_ = 0;
            current_ = parse(headerBytes_);
            if (!current_ || !begin(*current_)) return false;
            fragmentLeft_ = current_->fragmentSize;
        }

        const std::size_t take = std::min(data.size(), fragmentLeft_);
        Bytes& payload = assemblies_[index(current_->stream)].message.payload;
        payload.insert(payload.end(), data.begin(),
                       data.begin() + static_cast<std::ptrdiff_t>(take));
        fragmentLeft_ -= take;
        data = data.subspan(take);
        if (fragmentLeft_ > 0) return true;
        if (!finishFragment(handler)) return false;
    }
}

SendScheduler::Result SendScheduler::enqueue(Message message, bool droppable) {
    Lane& lane = lanes_[index(message.stream)];
    // Numera antes de qualquer descarte: a lacuna é o que avisa o receptor da perda.
    message.sequence = lane.nextSequence++;
    if (message.payload.size() > mux::maxMessageSize(message.stream)) return Result::Dropped;

    switch (message.stream) {
    case StreamId::Control:
        if (lane.queue.size() >= kMaxControlQueue) return Result::Overflow;
        break;
    case StreamId::Touch:
        if (droppable && lane.queue.size() >= kTouchPressure) return Result::Dropped;
        if (lane.queue.size() >= kMaxTouchQueue) return Result::Overflow;
        break;
    case StreamId::Playback:
    case StreamId::Microphone: dropExpiredAudio(lane); break;
    case StreamId::Screen:
    case StreamId::Camera: return enqueueVideo(lane, std::move(message));
    }
    lane.queue.push_back({std::move(message), clock_.now(), 0});
    return Result::Queued;
}

SendScheduler::Result SendScheduler::enqueueVideo(Lane& lane, Message&& message) {
    Result result = Result::Queued;
    if (message.keyframe) {
        // Um quadro de referência novo torna inútil tudo o que ainda não saiu.
        dropUnsent(lane);
        lane.waitingKeyframe = false;
    } else if (lane.waitingKeyframe) {
        return Result::Dropped;
    } else if (!lane.queue.empty() && clock_.now() - lane.queue.front().queuedAt > kVideoDeadline) {
        dropUnsent(lane);
        lane.waitingKeyframe = true;
        return Result::NeedKeyframe;
    }
    lane.queue.push_back({std::move(message), clock_.now(), 0});
    return result;
}

void SendScheduler::dropUnsent(Lane& lane) {
    std::erase_if(lane.queue, [](const Pending& pending) { return pending.sent == 0; });
}

void SendScheduler::dropExpiredAudio(Lane& lane) const {
    const Micros limit = clock_.now() - kAudioDeadline;
    std::erase_if(lane.queue, [limit](const Pending& pending) {
        return pending.sent == 0 && pending.queuedAt < limit;
    });
}

// Um fragmento por vez, por prioridade: um quadro grande não faz o toque nem a voz esperarem.
bool SendScheduler::next(Bytes& out) {
    for (const StreamId stream : kPriority) {
        Lane& lane = lanes_[index(stream)];
        ByteWriter writer(out);
        if (lane.abort) {
            Message aborted = std::move(*lane.abort);
            lane.abort.reset();
            aborted.payload.clear();
            writeHeader(writer, aborted, mux::kAbort, 0);
            return true;
        }
        if (stream == StreamId::Playback || stream == StreamId::Microphone) {
            dropExpiredAudio(lane);
        }
        if (lane.queue.empty()) continue;

        Pending& pending = lane.queue.front();
        const std::size_t left = pending.message.payload.size() - pending.sent;
        const std::size_t take = std::min(left, mux::kMaxFragment);
        std::uint8_t flags = 0;
        if (pending.sent == 0) flags |= mux::kStart;
        if (take == left) flags |= mux::kEnd;
        if (pending.message.keyframe) flags |= mux::kKeyframe;
        writeHeader(writer, pending.message, flags, static_cast<std::uint32_t>(take));
        writer.bytes(BytesView(pending.message.payload).subspan(pending.sent, take));
        pending.sent += take;
        if (take == left) lane.queue.pop_front();
        return true;
    }
    return false;
}

void SendScheduler::discard(StreamId stream) {
    Lane& lane = lanes_[index(stream)];
    if (!lane.queue.empty() && lane.queue.front().sent > 0) {
        lane.abort = std::move(lane.queue.front().message);
    }
    lane.queue.clear();
    lane.waitingKeyframe = stream == StreamId::Screen || stream == StreamId::Camera;
}

Micros SendScheduler::backlog(StreamId stream) const {
    const Lane& lane = lanes_[index(stream)];
    return lane.queue.empty() ? Micros{0} : clock_.now() - lane.queue.front().queuedAt;
}

bool SendScheduler::empty() const {
    return std::ranges::all_of(lanes_,
                               [](const Lane& lane) { return lane.queue.empty() && !lane.abort; });
}

} // namespace md
