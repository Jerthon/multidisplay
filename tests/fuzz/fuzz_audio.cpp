// Pacotes Opus inventados, com numeração e horários quaisquer. A saída precisa ser sempre audível.
#include <array>
#include <cmath>
#include <cstdlib>

#include "md/media/audio_receiver.hpp"
#include "records.hpp"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    // Um decodificador por execução custa caro; reaproveitar também testa a recuperação.
    static md::AudioReceiver receiver(2);
    std::array<float, 480 * 2> out{};
    md::fuzz::forEachRecord({data, size}, [&](md::BytesView record, md::Micros now) {
        md::ByteReader reader(record);
        md::Message message;
        message.stream = md::StreamId::Playback;
        message.sequence = reader.u32();
        // Os dois transportes já recusam instantes acima deste limite.
        message.captureUs = reader.u64() % (md::kMaxTimestampUs + 1);
        const md::BytesView packet = reader.bytes(reader.remaining());
        message.payload.assign(packet.begin(), packet.end());
        receiver.push(message, now);
        (void)receiver.pull(out, now);
        for (const float sample : out) {
            if (!std::isfinite(sample)) std::abort();
        }
    });
    receiver.flush();
    return 0;
}
