// Pacotes de vídeo fora de ordem, repetidos, cortados ou inventados, com o tempo avançando.
#include <cstdlib>

#include "md/core/mux.hpp"
#include "md/media/h264.hpp"
#include "md/media/rtp.hpp"
#include "records.hpp"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    md::rtp::VideoReceiver receiver(
        md::StreamId::Screen,
        {.frame =
             [](md::Message&& frame) {
                 if (frame.payload.size() > md::mux::maxMessageSize(md::StreamId::Screen)) {
                     std::abort();
                 }
                 md::h264::forEachNal(frame.payload, [](md::BytesView nal) {
                     if (nal.empty()) std::abort();
                 });
                 (void)md::h264::startsSequence(frame.payload);
             },
         .nack = [](std::span<const std::uint16_t>) {},
         .requestKeyframe = [] {}});
    md::fuzz::forEachRecord({data, size}, [&](md::BytesView packet, md::Micros now) {
        (void)md::rtp::parse(packet);
        (void)md::rtp::parseFeedback(packet);
        receiver.receive(packet, now);
        receiver.tick(now);
    });
    return 0;
}
