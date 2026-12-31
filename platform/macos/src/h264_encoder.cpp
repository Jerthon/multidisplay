#include "md/macos/h264_encoder.hpp"

#include <algorithm>
#include <array>
#include <condition_variable>
#include <cstddef>
#include <mutex>

#include <CoreMedia/CoreMedia.h>

#include "md/core/log.hpp"
#include "md/media/h264.hpp"

namespace md {
namespace {

// Cinco minutos no ritmo cheio. Cada quadro de referência custa uma rajada na rede, e os que fazem falta
// são pedidos.
constexpr std::int32_t kKeyframeInterval = 18'000;
// Sem o modo de baixa latência, a taxa só vale na média, e isto segura as rajadas.
constexpr double kBurstPeriod = 1.0;

constexpr Size kTrialSize{1280, 720};
constexpr std::int32_t kTrialFps = 30;
constexpr int kTrialFrames = 4;
constexpr Millis kTrialLimit{3'000};

// O que o VideoToolbox devolve com cada quadro, mesmo com os que perde: o instante da captura e, no último
// bit, se ele deveria ser de referência.
void* toMark(Micros captured, bool keyframe) {
    return reinterpret_cast<void*>(static_cast<std::uintptr_t>(captured.count()) << 1U |
                                   (keyframe ? 1U : 0U));
}

// Os parâmetros da sequência, que o VideoToolbox guarda à parte.
Bytes parametersOf(CMSampleBufferRef sample) {
    Bytes result;
    CMFormatDescriptionRef format = CMSampleBufferGetFormatDescription(sample);
    std::size_t count = 0;
    CMVideoFormatDescriptionGetH264ParameterSetAtIndex(format, 0, nullptr, nullptr, &count,
                                                       nullptr);
    for (std::size_t i = 0; i < count; ++i) {
        const std::uint8_t* data = nullptr;
        std::size_t size = 0;
        if (CMVideoFormatDescriptionGetH264ParameterSetAtIndex(format, i, &data, &size, nullptr,
                                                               nullptr) == noErr) {
            h264::appendNal(result, BytesView(data, size));
        }
    }
    return result;
}

// As unidades da imagem. O VideoToolbox põe o tamanho antes de cada uma, sempre em quatro bytes, e o
// Annex B usa códigos de início.
Bytes unitsOf(CMSampleBufferRef sample) {
    CMBlockBufferRef block = CMSampleBufferGetDataBuffer(sample);
    Bytes sized(block != nullptr ? CMBlockBufferGetDataLength(block) : 0);
    if (sized.empty() ||
        CMBlockBufferCopyDataBytes(block, 0, sized.size(), sized.data()) != noErr) {
        return {};
    }
    Bytes result;
    result.reserve(sized.size() + 16);
    ByteReader reader(sized);
    while (reader.remaining() > 0) {
        const BytesView unit = reader.bytes(reader.u32());
        if (!reader.ok()) return {};
        h264::appendNal(result, unit);
    }
    return result;
}

} // namespace

std::unique_ptr<H264Encoder> H264Encoder::open(const VideoCodec& codec, const Settings& settings,
                                               Output output) {
    std::unique_ptr<H264Encoder> encoder(new H264Encoder(codec.lowLatency, std::move(output)));
    return encoder->create(settings) ? std::move(encoder) : nullptr;
}

H264Encoder::~H264Encoder() {
    if (!session_) return;
    VTCompressionSessionCompleteFrames(session_.get(), kCMTimeInvalid);
    VTCompressionSessionInvalidate(session_.get());
}

bool H264Encoder::create(const Settings& settings) {
    settings_ = settings;
    const auto specification = cf::dictionary(
        {{lowLatency_ ? kVTVideoEncoderSpecification_EnableLowLatencyRateControl
                      : kVTVideoEncoderSpecification_EnableHardwareAcceleratedVideoEncoder,
          kCFBooleanTrue}});
    VTCompressionSessionRef session = nullptr;
    const OSStatus status = VTCompressionSessionCreate(
        nullptr, settings.video.width, settings.video.height, kCMVideoCodecType_H264,
        specification.get(), nullptr, nullptr, finished, this, &session);
    session_.reset(session);
    if (status != noErr || !session_) {
        log::debug("vídeo", "o VideoToolbox não abriu o codificador ({})", status);
        return false;
    }
    // Nos outros perfis, muitos decodificadores seguram quadros à espera de uma reordenação que nunca
    // vem.
    const bool plain =
        set(kVTCompressionPropertyKey_AllowFrameReordering, kCFBooleanFalse) &&
        (set(kVTCompressionPropertyKey_ProfileLevel,
             kVTProfileLevel_H264_ConstrainedBaseline_AutoLevel) ||
         set(kVTCompressionPropertyKey_ProfileLevel, kVTProfileLevel_H264_Baseline_AutoLevel));
    if (!plain) return false;
    set(kVTCompressionPropertyKey_RealTime, kCFBooleanTrue);
    set(kVTCompressionPropertyKey_PrioritizeEncodingSpeedOverQuality, kCFBooleanTrue);
    set(kVTCompressionPropertyKey_MaxKeyFrameInterval, cf::number(kKeyframeInterval).get());
    set(kVTCompressionPropertyKey_ColorPrimaries, kCVImageBufferColorPrimaries_ITU_R_709_2);
    set(kVTCompressionPropertyKey_TransferFunction, kCVImageBufferTransferFunction_ITU_R_709_2);
    set(kVTCompressionPropertyKey_YCbCrMatrix, kCVImageBufferYCbCrMatrix_ITU_R_709_2);
    setRate(settings.bitrate, settings.fps);
    return VTCompressionSessionPrepareToEncodeFrames(session_.get()) == noErr;
}

bool H264Encoder::set(CFStringRef property, CFTypeRef value) const {
    const OSStatus status = VTSessionSetProperty(session_.get(), property, value);
    if (status == noErr) return true;
    log::debug("vídeo", "o codificador não aceita {} ({})", cf::string(property), status);
    return false;
}

void H264Encoder::setRate(std::uint32_t bitrate, std::int32_t fps) {
    settings_.bitrate = bitrate;
    settings_.fps = fps;
    // Mais do que isto, e o VideoToolbox declararia um nível que o aparelho pode não decodificar.
    const std::uint32_t allowed = std::min(bitrate, h264::levelBitrate(settings_.video, fps));
    set(kVTCompressionPropertyKey_ExpectedFrameRate, cf::number(fps).get());
    set(kVTCompressionPropertyKey_AverageBitRate,
        cf::number(static_cast<std::int32_t>(allowed)).get());
    // Recusado no modo de baixa latência, que já cuida disso.
    if (lowLatency_) return;
    const auto bytes = cf::number(static_cast<std::int32_t>(allowed / 8 * 3 / 2));
    const auto period = cf::number(kBurstPeriod);
    std::array<CFTypeRef, 2> limit{bytes.get(), period.get()};
    const cf::Owned<CFArrayRef> limits(CFArrayCreate(
        nullptr, limit.data(), static_cast<CFIndex>(limit.size()), &kCFTypeArrayCallBacks));
    set(kVTCompressionPropertyKey_DataRateLimits, limits.get());
}

bool H264Encoder::hardware() const {
    CFBooleanRef answer = nullptr;
    VTSessionCopyProperty(session_.get(),
                          kVTCompressionPropertyKey_UsingHardwareAcceleratedVideoEncoder, nullptr,
                          &answer);
    const cf::Owned<CFBooleanRef> used(answer);
    return used && CFBooleanGetValue(used.get());
}

bool H264Encoder::encode(CVPixelBufferRef image, Micros captured, bool keyframe) {
    const auto options = cf::dictionary({{kVTEncodeFrameOptionKey_ForceKeyFrame, kCFBooleanTrue}});
    const CMTime time = CMTimeMake(captured.count(), 1'000'000);
    const OSStatus status = VTCompressionSessionEncodeFrame(
        session_.get(), image, time, kCMTimeInvalid, keyframe ? options.get() : nullptr,
        toMark(captured, keyframe), nullptr);
    if (status != noErr) {
        log::warn("vídeo", "o codificador recusou a imagem ({})", status);
        return false;
    }
    // Só o modo de baixa latência promete não esperar pela imagem seguinte, que em uma tela parada pode
    // demorar.
    return lowLatency_ || VTCompressionSessionCompleteFrames(session_.get(), time) == noErr;
}

void H264Encoder::finished(void* self, void* mark, OSStatus status, VTEncodeInfoFlags flags,
                           CMSampleBufferRef sample) {
    const auto value = reinterpret_cast<std::uintptr_t>(mark);
    Frame frame;
    frame.captured = Micros{static_cast<Micros::rep>(value >> 1U)};
    frame.keyframe = (value & 1U) != 0;
    if (status != noErr) log::warn("vídeo", "o codificador perdeu uma imagem ({})", status);
    if (status == noErr && sample != nullptr && (flags & kVTEncodeInfo_FrameDropped) == 0) {
        Bytes units = unitsOf(sample);
        const bool keyframe = h264::isKeyframe(units);
        if (keyframe) {
            Bytes whole = parametersOf(sample);
            h264::completeParameters(whole);
            whole.insert(whole.end(), units.begin(), units.end());
            units = std::move(whole);
        }
        if (!units.empty()) frame.keyframe = keyframe;
        frame.annexB = std::move(units);
    }
    static_cast<const H264Encoder*>(self)->output_(std::move(frame));
}

// ---- Escolha ----

namespace {

// Uma imagem em movimento, para o ensaio ter o que codificar.
cf::Owned<CVPixelBufferRef> trialImage(std::size_t shift) {
    const auto shared = cf::dictionary({});
    // É o tipo de memória que a placa de vídeo lê, o mesmo das imagens da tela.
    const auto attributes = cf::dictionary({{kCVPixelBufferIOSurfacePropertiesKey, shared.get()}});
    CVPixelBufferRef created = nullptr;
    CVPixelBufferCreate(nullptr, kTrialSize.width, kTrialSize.height,
                        kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange, attributes.get(),
                        &created);
    cf::Owned<CVPixelBufferRef> image(created);
    if (!image || CVPixelBufferLockBaseAddress(created, 0) != kCVReturnSuccess) return nullptr;
    // As cores têm metade das linhas e das colunas, com dois valores em cada coluna.
    const std::size_t width = CVPixelBufferGetWidth(created);
    for (std::size_t plane = 0; plane < 2; ++plane) {
        auto* pixels =
            static_cast<std::uint8_t*>(CVPixelBufferGetBaseAddressOfPlane(created, plane));
        const std::size_t stride = CVPixelBufferGetBytesPerRowOfPlane(created, plane);
        const std::size_t rows = CVPixelBufferGetHeightOfPlane(created, plane);
        for (std::size_t y = 0; y < rows; ++y) {
            for (std::size_t x = 0; x < width; ++x) {
                pixels[y * stride + x] =
                    static_cast<std::uint8_t>(64 + (x / 4 + y / 4 + shift) % 128);
            }
        }
    }
    CVPixelBufferUnlockBaseAddress(created, 0);
    return image;
}

// Abrir não basta: um codificador pode aceitar os ajustes e só falhar com a imagem. E cada quadro precisa
// sair sem esperar pelo seguinte.
bool works(VideoCodec& codec) {
    struct Trial {
        std::mutex mutex;
        std::condition_variable arrived;
        int frames = 0;
        bool decodable = false;
    } trial;
    const auto encoder = H264Encoder::open(
        codec, {kTrialSize, kTrialFps, 4'000'000}, [&trial](H264Encoder::Frame&& frame) {
            const std::lock_guard lock(trial.mutex);
            if (trial.frames++ == 0) trial.decodable = h264::startsSequence(frame.annexB);
            trial.arrived.notify_all();
        });
    if (!encoder) return false;
    for (int step = 0; step < kTrialFrames; ++step) {
        const auto image = trialImage(static_cast<std::size_t>(step) * 8);
        const Micros time{(step + 1) * 1'000'000 / kTrialFps};
        if (!image || !encoder->encode(image.get(), time, step == 0)) return false;
        std::unique_lock lock(trial.mutex);
        if (!trial.arrived.wait_for(lock, kTrialLimit, [&] { return trial.frames > step; })) {
            return false;
        }
    }
    codec.hardware = encoder->hardware();
    const std::lock_guard lock(trial.mutex);
    return trial.decodable;
}

} // namespace

std::optional<VideoCodec> findEncoder() {
    for (const bool lowLatency : {true, false}) {
        VideoCodec codec{"VideoToolbox", false, lowLatency};
        if (works(codec)) return codec;
    }
    return std::nullopt;
}

} // namespace md
