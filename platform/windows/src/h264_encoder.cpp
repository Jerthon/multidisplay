#include "h264_encoder.hpp"

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstdlib>
#include <mutex>
#include <string_view>
#include <utility>

#include <codecapi.h>
#include <icodecapi.h>
#include <mferror.h>

#include "md/core/log.hpp"
#include "md/media/h264.hpp"

namespace md::win {
namespace {

// Quanto da taxa um quadro pode gastar de uma vez. Uma página inteira que muda viraria uma rajada, que
// atrasa todo o resto na rede.
constexpr std::uint32_t kBurstMs = 100;
// Cada quadro de referência custa uma rajada, e os que fazem falta são pedidos.
constexpr std::uint32_t kKeyframeInterval = 3'000;
constexpr DWORD kImages = 3;
// A placa costuma responder em poucos milissegundos.
constexpr Millis kRoomLimit{100};

constexpr Size kTrialSize{1280, 720};
constexpr int kTrialFrames = 4;
constexpr int kTrialKeyframe = 2;
constexpr Millis kTrialLimit{3'000};

bool set(ICodecAPI* codec, const GUID& property, std::uint32_t value) {
    VARIANT variant{};
    variant.vt = VT_UI4;
    variant.ulVal = value;
    return SUCCEEDED(codec->SetValue(&property, &variant));
}

bool turnOn(ICodecAPI* codec, const GUID& property) {
    VARIANT variant{};
    variant.vt = VT_BOOL;
    variant.boolVal = VARIANT_TRUE;
    return SUCCEEDED(codec->SetValue(&property, &variant));
}

// Chama a ação a cada aviso do codificador da placa.
class Listener final : public ComObject<IMFAsyncCallback> {
  public:
    explicit Listener(std::function<void(IMFAsyncResult*)> action) : action_(std::move(action)) {}

    STDMETHODIMP QueryInterface(REFIID id, void** object) override {
        return answer<IMFAsyncCallback>(this, id, object);
    }
    STDMETHODIMP GetParameters(DWORD*, DWORD*) override { return E_NOTIMPL; }
    STDMETHODIMP Invoke(IMFAsyncResult* result) override {
        action_(result);
        return S_OK;
    }

  private:
    const std::function<void(IMFAsyncResult*)> action_;
};

} // namespace

struct H264Encoder::Impl : std::enable_shared_from_this<Impl> {
    [[nodiscard]] bool open(const VideoCodec& codec, const Settings& settings);
    [[nodiscard]] bool negotiate(const Settings& settings, std::uint32_t profile);
    void tune(std::uint32_t bitrate) const;
    [[nodiscard]] bool listen();
    void handle(IMFAsyncResult* result);
    // Um quadro pronto. Vazio quando não há mais nenhum.
    struct Encoded {
        Bytes data;
        Micros captured{0};
    };
    [[nodiscard]] std::optional<Encoded> pull();
    void deliver(Encoded&& encoded) const;
    [[nodiscard]] Bytes sequenceHeader() const;

    Output output;
    Com<IMFTransform> transform;
    Com<ICodecAPI> codec;
    Com<IMFMediaEventGenerator> events; // só nos da placa
    Com<IMFVideoSampleAllocatorEx> images;
    Size video;
    LONGLONG duration = 0;

    // Protege o codificador: os avisos da placa chegam em outra thread.
    std::mutex mutex;
    std::condition_variable changed;
    int room = 0; // quadros que a placa aceita agora
    bool broken = false;
    // Impede que uma entrega continue depois de o objeto público terminar.
    mutable std::mutex audience;
    bool closed = false;
};

std::unique_ptr<H264Encoder> H264Encoder::open(const VideoCodec& codec, const Settings& settings,
                                               Output output) {
    auto impl = std::make_shared<Impl>();
    impl->output = std::move(output);
    if (!impl->open(codec, settings)) return nullptr;
    return std::unique_ptr<H264Encoder>(new H264Encoder(std::move(impl)));
}

H264Encoder::H264Encoder(std::shared_ptr<Impl> impl) : impl_(std::move(impl)) {}

H264Encoder::~H264Encoder() {
    {
        const std::lock_guard lock(impl_->audience);
        impl_->closed = true;
    }
    const std::lock_guard lock(impl_->mutex);
    impl_->transform->ProcessMessage(MFT_MESSAGE_COMMAND_FLUSH, 0);
    impl_->transform->ProcessMessage(MFT_MESSAGE_NOTIFY_END_STREAMING, 0);
    // Sem isto, o codificador da placa e quem o ouve se manteriam vivos um ao outro.
    Com<IMFShutdown> shutdown;
    if (SUCCEEDED(impl_->transform.As(&shutdown))) shutdown->Shutdown();
}

bool H264Encoder::Impl::open(const VideoCodec& wanted, const Settings& settings) {
    transform = create(wanted, true);
    if (!transform) return false;
    Com<IMFAttributes> attributes;
    UINT32 hardware = 0;
    if (SUCCEEDED(transform->GetAttributes(attributes.GetAddressOf()))) {
        attributes->GetUINT32(MF_TRANSFORM_ASYNC, &hardware);
        // Quem usa um codificador da placa diz antes que sabe esperar pelos avisos dele.
        if (hardware != 0) attributes->SetUINT32(MF_TRANSFORM_ASYNC_UNLOCK, TRUE);
        attributes->SetUINT32(MF_LOW_LATENCY, TRUE);
    }
    transform.As(&codec);
    video = settings.video;
    duration = toSampleTime(Micros{1'000'000 / settings.fps});
    // Nos outros perfis, muitos decodificadores seguram quadros à espera de uma reordenação que nunca
    // vem.
    if (!negotiate(settings, eAVEncH264VProfile_ConstrainedBase) &&
        !negotiate(settings, eAVEncH264VProfile_Base)) {
        return false;
    }
    tune(settings.bitrate);
    const Com<IMFMediaType> image = imageType(video, settings.fps);
    if (FAILED(MediaFoundation::get()->createAllocator(IID_PPV_ARGS(images.GetAddressOf()))) ||
        FAILED(images->InitializeSampleAllocatorEx(1, kImages, nullptr, image.Get()))) {
        return false;
    }
    if (hardware != 0 && !listen()) return false;
    return SUCCEEDED(transform->ProcessMessage(MFT_MESSAGE_NOTIFY_BEGIN_STREAMING, 0)) &&
           SUCCEEDED(transform->ProcessMessage(MFT_MESSAGE_NOTIFY_START_OF_STREAM, 0));
}

bool H264Encoder::Impl::negotiate(const Settings& settings, std::uint32_t profile) {
    // Parte dos ajustes só vale se vier antes dos formatos; outra parte, só depois.
    tune(settings.bitrate);
    Com<IMFMediaType> result;
    if (FAILED(MediaFoundation::get()->createType(result.GetAddressOf()))) return false;
    result->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    result->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_H264);
    result->SetUINT32(MF_MT_AVG_BITRATE, settings.bitrate);
    result->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
    result->SetUINT32(MF_MT_MPEG2_PROFILE, profile);
    MFSetAttributeSize(result.Get(), MF_MT_FRAME_SIZE, static_cast<UINT32>(settings.video.width),
                       static_cast<UINT32>(settings.video.height));
    MFSetAttributeRatio(result.Get(), MF_MT_FRAME_RATE, static_cast<UINT32>(settings.fps), 1);
    MFSetAttributeRatio(result.Get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
    describeColors(result.Get());
    return SUCCEEDED(transform->SetOutputType(0, result.Get(), 0)) &&
           SUCCEEDED(transform->SetInputType(0, imageType(settings.video, settings.fps).Get(), 0));
}

// Cada fabricante aceita uma parte destes ajustes. O ensaio do início diz se o que sobrou serve.
void H264Encoder::Impl::tune(std::uint32_t bitrate) const {
    if (!codec) return;
    set(codec.Get(), CODECAPI_AVEncCommonRateControlMode, eAVEncCommonRateControlMode_CBR);
    set(codec.Get(), CODECAPI_AVEncCommonMeanBitRate, bitrate);
    set(codec.Get(), CODECAPI_AVEncCommonBufferSize, bitrate / 8 * kBurstMs / 1000);
    set(codec.Get(), CODECAPI_AVEncMPVGOPSize, kKeyframeInterval);
    set(codec.Get(), CODECAPI_AVEncMPVDefaultBPictureCount, 0);
    turnOn(codec.Get(), CODECAPI_AVLowLatencyMode);
}

// ---- Codificador da placa ----

bool H264Encoder::Impl::listen() {
    if (FAILED(transform.As(&events))) return false;
    Com<IMFAsyncCallback> listener;
    listener.Attach(new Listener([weak = weak_from_this()](IMFAsyncResult* result) {
        if (const auto self = weak.lock()) self->handle(result);
    }));
    return SUCCEEDED(events->BeginGetEvent(listener.Get(), listener.Get()));
}

void H264Encoder::Impl::handle(IMFAsyncResult* result) {
    Com<IMFMediaEvent> event;
    MediaEventType type = MEUnknown;
    std::optional<Encoded> encoded;
    {
        const std::lock_guard lock(mutex);
        // Falha também quando o codificador foi encerrado, e então não há mais o que ouvir.
        if (FAILED(events->EndGetEvent(result, event.GetAddressOf()))) return;
        event->GetType(&type);
        if (type == METransformNeedInput) ++room;
        if (type == METransformHaveOutput) encoded = pull();
        if (type == MEError) broken = true;
    }
    changed.notify_all();
    if (encoded) deliver(std::move(*encoded));
    Com<IUnknown> listener;
    Com<IMFAsyncCallback> next;
    if (SUCCEEDED(result->GetState(listener.GetAddressOf())) && SUCCEEDED(listener.As(&next))) {
        events->BeginGetEvent(next.Get(), next.Get());
    }
}

// ---- Quadros ----

H264Encoder::Result H264Encoder::encode(const std::function<void(const pixels::Nv12& image)>& draw,
                                        Micros captured, bool keyframe) {
    Impl& self = *impl_;
    Com<IMFSample> sample;
    if (FAILED(self.images->AllocateSample(sample.GetAddressOf()))) return Result::Busy;
    {
        const MappedImage image(sample.Get(), self.video, self.video.height);
        if (!image.valid()) return Result::Failed;
        draw(image.image());
    }
    sample->SetSampleTime(toSampleTime(captured));
    sample->SetSampleDuration(self.duration);

    std::unique_lock lock(self.mutex);
    if (self.events) {
        const bool answered =
            self.changed.wait_for(lock, kRoomLimit, [&] { return self.room > 0 || self.broken; });
        if (self.broken) return Result::Failed;
        if (!answered) return Result::Busy;
        --self.room;
    }
    if (keyframe && self.codec) set(self.codec.Get(), CODECAPI_AVEncVideoForceKeyFrame, 1);
    if (FAILED(self.transform->ProcessInput(0, sample.Get(), 0))) return Result::Failed;
    if (self.events) return Result::Accepted;
    std::vector<Impl::Encoded> ready;
    while (auto encoded = self.pull()) ready.push_back(std::move(*encoded));
    lock.unlock();
    for (Impl::Encoded& encoded : ready) self.deliver(std::move(encoded));
    return Result::Accepted;
}

std::optional<H264Encoder::Impl::Encoded> H264Encoder::Impl::pull() {
    while (true) {
        MFT_OUTPUT_STREAM_INFO info{};
        transform->GetOutputStreamInfo(0, &info);
        const MediaFoundation& library = *MediaFoundation::get();
        MFT_OUTPUT_DATA_BUFFER slot{};
        Com<IMFSample> sample;
        // Uns trazem a própria memória; outros escrevem na de quem pede.
        if ((info.dwFlags &
             (MFT_OUTPUT_STREAM_PROVIDES_SAMPLES | MFT_OUTPUT_STREAM_CAN_PROVIDE_SAMPLES)) == 0) {
            Com<IMFMediaBuffer> buffer;
            if (FAILED(library.createSample(sample.GetAddressOf())) ||
                FAILED(library.createBuffer(info.cbSize, buffer.GetAddressOf())) ||
                FAILED(sample->AddBuffer(buffer.Get()))) {
                return std::nullopt;
            }
            slot.pSample = sample.Get();
        }
        DWORD status = 0;
        const HRESULT result = transform->ProcessOutput(0, 1, &slot, &status);
        if (!sample) sample.Attach(slot.pSample);
        if (slot.pEvents != nullptr) slot.pEvents->Release();
        if (result == MF_E_TRANSFORM_STREAM_CHANGE) {
            Com<IMFMediaType> type;
            if (FAILED(transform->GetOutputAvailableType(0, 0, type.GetAddressOf())) ||
                FAILED(transform->SetOutputType(0, type.Get(), 0))) {
                broken = true;
                return std::nullopt;
            }
            // O da placa avisa de novo quando houver o que ler no formato novo.
            if (events) return std::nullopt;
            continue;
        }
        if (FAILED(result)) {
            broken = broken || result != MF_E_TRANSFORM_NEED_MORE_INPUT;
            return std::nullopt;
        }
        LONGLONG time = 0;
        sample->GetSampleTime(&time);
        Encoded encoded{contentOf(sample.Get()), fromSampleTime(time)};
        // Alguns só dizem os parâmetros à parte, e sem eles o aparelho não começa a decodificar.
        if (h264::isKeyframe(encoded.data) && !h264::startsSequence(encoded.data)) {
            Bytes whole = sequenceHeader();
            whole.insert(whole.end(), encoded.data.begin(), encoded.data.end());
            encoded.data = std::move(whole);
        }
        return encoded;
    }
}

Bytes H264Encoder::Impl::sequenceHeader() const {
    Com<IMFMediaType> type;
    UINT32 size = 0;
    if (FAILED(transform->GetOutputCurrentType(0, type.GetAddressOf())) ||
        FAILED(type->GetBlobSize(MF_MT_MPEG_SEQUENCE_HEADER, &size))) {
        return {};
    }
    Bytes header(size);
    type->GetBlob(MF_MT_MPEG_SEQUENCE_HEADER, header.data(), size, nullptr);
    return header;
}

void H264Encoder::Impl::deliver(Encoded&& encoded) const {
    const bool keyframe = h264::isKeyframe(encoded.data);
    if (keyframe) h264::completeParameters(encoded.data);
    const std::lock_guard lock(audience);
    if (!closed) output(std::move(encoded.data), encoded.captured, keyframe);
}

bool H264Encoder::setBitrate(std::uint32_t bps) {
    const std::lock_guard lock(impl_->mutex);
    if (!impl_->codec || !set(impl_->codec.Get(), CODECAPI_AVEncCommonMeanBitRate, bps)) {
        return false;
    }
    set(impl_->codec.Get(), CODECAPI_AVEncCommonBufferSize, bps / 8 * kBurstMs / 1000);
    return true;
}

// ---- Escolha ----

namespace {

// Uma imagem em movimento, para o ensaio ter o que codificar.
void drawTrial(const pixels::Nv12& image, int frame) {
    for (std::int32_t y = 0; y < image.size.height * 3 / 2; ++y) {
        std::uint8_t* line = image.luma + static_cast<std::size_t>(y) * image.stride;
        if (y >= image.size.height) {
            line = image.chroma + static_cast<std::size_t>(y - image.size.height) * image.stride;
        }
        for (std::int32_t x = 0; x < image.size.width; ++x) {
            line[x] = static_cast<std::uint8_t>(64 + (x / 4 + y / 4 + frame * 8) % 128);
        }
    }
}

// Existir não basta: uma placa sem driver ou ocupada só falha na hora de codificar. Cada quadro precisa
// sair sem esperar pelo seguinte, que em uma tela parada pode demorar, e o de referência, sair quando
// pedido: sem ele, a imagem congelaria no aparelho depois de uma perda na rede.
bool works(const VideoCodec& codec) {
    struct Trial {
        std::mutex mutex;
        std::condition_variable arrived;
        int frames = 0;
        int starts = 0; // por onde o aparelho consegue começar
    } trial;
    const auto encoder =
        H264Encoder::open(codec, {kTrialSize, 30, 4'000'000}, [&trial](Bytes&& data, Micros, bool) {
            const std::lock_guard lock(trial.mutex);
            const bool asked = trial.frames == 0 || trial.frames == kTrialKeyframe;
            if (asked && h264::startsSequence(data)) ++trial.starts;
            ++trial.frames;
            trial.arrived.notify_all();
        });
    if (!encoder) return false;
    const Micros limit = SteadyClock::instance().now() + kTrialLimit;
    const auto left = [&] { return limit - SteadyClock::instance().now(); };
    for (int frame = 0; frame < kTrialFrames; ++frame) {
        H264Encoder::Result result = H264Encoder::Result::Busy;
        while (result == H264Encoder::Result::Busy && left() > Micros{0}) {
            result =
                encoder->encode([frame](const pixels::Nv12& image) { drawTrial(image, frame); },
                                Micros{frame * 33'333}, frame == 0 || frame == kTrialKeyframe);
        }
        std::unique_lock lock(trial.mutex);
        if (result != H264Encoder::Result::Accepted ||
            !trial.arrived.wait_for(lock, left(), [&] { return trial.frames > frame; })) {
            return false;
        }
    }
    return trial.starts == 2;
}

} // namespace

std::optional<VideoCodec> findEncoder() {
    // Permite forçar um codificador ao investigar problemas em uma máquina específica.
    const char* forced = std::getenv("MULTIDISPLAY_ENCODER");
    for (VideoCodec& codec : encoders()) {
        if (forced != nullptr && codec.label.find(forced) == std::string::npos) continue;
        if (works(codec)) return std::move(codec);
        log::warn("vídeo", "{} não serve", codec.label);
    }
    return std::nullopt;
}

} // namespace md::win
