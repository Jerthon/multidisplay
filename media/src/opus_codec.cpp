#include "md/media/opus_codec.hpp"

#include <opus.h>

#include "md/core/log.hpp"

namespace md {
namespace {

constexpr int kPlaybackBitrate = 128'000;
constexpr int kVoiceBitrate = 32'000;
// Perda que o codificador de voz deve tolerar com redundância embutida.
constexpr int kExpectedLossPercent = 5;

} // namespace

void OpusFrameEncoder::Deleter::operator()(OpusEncoder* encoder) const {
    opus_encoder_destroy(encoder);
}

void OpusFrameDecoder::Deleter::operator()(OpusDecoder* decoder) const {
    opus_decoder_destroy(decoder);
}

OpusFrameEncoder::OpusFrameEncoder(AudioPurpose purpose)
    : channels_(purpose == AudioPurpose::Playback ? 2 : 1) {
    const bool voice = purpose == AudioPurpose::Voice;
    int error = OPUS_OK;
    // Reprodução usa o modo de menor atraso; voz mantém o modo que oferece redundância.
    encoder_.reset(opus_encoder_create(
        kSampleRate, channels_,
        voice ? OPUS_APPLICATION_VOIP : OPUS_APPLICATION_RESTRICTED_LOWDELAY, &error));
    if (error != OPUS_OK || !encoder_) {
        encoder_.reset();
        log::error("áudio", "codificador Opus indisponível: {}", opus_strerror(error));
        return;
    }
    opus_encoder_ctl(encoder_.get(), OPUS_SET_BITRATE(voice ? kVoiceBitrate : kPlaybackBitrate));
    opus_encoder_ctl(encoder_.get(), OPUS_SET_COMPLEXITY(voice ? 8 : 6));
    if (voice) {
        opus_encoder_ctl(encoder_.get(), OPUS_SET_SIGNAL(OPUS_SIGNAL_VOICE));
        opus_encoder_ctl(encoder_.get(), OPUS_SET_INBAND_FEC(1));
        opus_encoder_ctl(encoder_.get(), OPUS_SET_PACKET_LOSS_PERC(kExpectedLossPercent));
    }
}

Bytes OpusFrameEncoder::encode(std::span<const float> interleaved) {
    if (!encoder_ || interleaved.size() != static_cast<std::size_t>(channels_) * kFrameSamples) {
        return {};
    }
    Bytes packet(kMaxOpusPacket);
    const opus_int32 size =
        opus_encode_float(encoder_.get(), interleaved.data(), kFrameSamples, packet.data(),
                          static_cast<opus_int32>(packet.size()));
    packet.resize(size > 0 ? static_cast<std::size_t>(size) : 0);
    return packet;
}

OpusFrameDecoder::OpusFrameDecoder(int channels) : channels_(channels) {
    int error = OPUS_OK;
    decoder_.reset(opus_decoder_create(kSampleRate, channels_, &error));
    if (error != OPUS_OK) {
        decoder_.reset();
        log::error("áudio", "decodificador Opus indisponível: {}", opus_strerror(error));
    }
}

bool OpusFrameDecoder::decode(BytesView packet, std::span<float> out) {
    if (!decoder_ || packet.empty()) return false;
    // O pacote vem da rede: a duração declarada precisa ser a combinada, nem mais nem menos.
    if (opus_packet_get_nb_samples(packet.data(), static_cast<opus_int32>(packet.size()),
                                   kSampleRate) != kFrameSamples) {
        return false;
    }
    return opus_decode_float(decoder_.get(), packet.data(), static_cast<opus_int32>(packet.size()),
                             out.data(), kFrameSamples, 0) == kFrameSamples;
}

bool OpusFrameDecoder::recover(BytesView next, std::span<float> out) {
    if (!decoder_ || next.empty()) return false;
    return opus_decode_float(decoder_.get(), next.data(), static_cast<opus_int32>(next.size()),
                             out.data(), kFrameSamples, 1) == kFrameSamples;
}

bool OpusFrameDecoder::conceal(std::span<float> out) {
    return decoder_ && opus_decode_float(decoder_.get(), nullptr, 0, out.data(), kFrameSamples,
                                         0) == kFrameSamples;
}

void OpusFrameDecoder::reset() {
    if (decoder_) opus_decoder_ctl(decoder_.get(), OPUS_RESET_STATE);
}

} // namespace md
