// Pipelines do GStreamer. Um codec só é escolhido depois de processar uma imagem de verdade.
#include "md/linux/video.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <format>
#include <future>
#include <thread>
#include <utility>

#include <gst/app/gstappsink.h>
#include <gst/app/gstappsrc.h>
#include <gst/base/gstbasesrc.h>
#include <gst/gst.h>
#include <gst/video/video.h>

#include "md/core/log.hpp"
#include "md/linux/pipewire_nodes.hpp"
#include "md/media/h264.hpp"

namespace md {
namespace {

// Descrição de um codificador: propriedades fixas e o que muda com a taxa.
struct EncoderSpec {
    const char* element;
    const char* label;
    bool hardware;
    const char* format; // as placas só aceitam NV12, e o OpenH264, só I420
    const char* properties;
    std::uint32_t bitrateDivisor;
    // Quanta taxa um único quadro pode gastar de uma vez, em milissegundos, e onde se diz isso. Sem
    // um teto, uma página inteira que muda vira uma rajada que atrasa todo o resto na rede.
    const char* burstProperty = nullptr;
    std::uint32_t burstMs = 0;
    // Menor mudança de taxa que compensa quando cada uma custa um quadro de referência.
    double rateStep = 0.0;
    // Onde se diz a maior taxa do nível da imagem. Sem ela, o OpenH264 salta para o nível 5.1 na
    // primeira mudança de taxa: gasta um quadro de referência, e há decodificador que trava.
    const char* ceilingProperty = nullptr;
};
// Sem quadros B e com quadros de referência só sob pedido: cada um custa uma rajada na rede.
constexpr const char* kVaProperties =
    "rate-control=cbr b-frames=0 ref-frames=1 key-int-max=1024 target-usage=6";
constexpr std::array<EncoderSpec, 5> kEncoders{{
    {"nvh264enc", "NVIDIA NVENC", true, "NV12",
     "preset=p3 tune=ultra-low-latency rc-mode=cbr zerolatency=true gop-size=-1", 1000,
     "vbv-buffer-size", 100},
    // Meio segundo é o menor teto que o elemento aceita; abaixo dele, volta ao padrão de dois.
    {"vah264enc", "VA-API", true, "NV12", kVaProperties, 1000, "cpb-size", 500, 0.2},
    // O único que os chips mais novos da Intel oferecem.
    {"vah264lpenc", "VA-API de baixo consumo", true, "NV12", kVaProperties, 1000, "cpb-size", 500,
     0.2},
    // Vem antes do x264 porque reconhece rolagem e troca de página: o texto que acabou de rolar já
    // chega nítido, e no x264 leva mais de um segundo.
    {"openh264enc", "OpenH264 (CPU)", false, "I420",
     "usage-type=screen complexity=low rate-control=bitrate gop-size=18000 multi-thread=4 "
     "slice-mode=n-slices num-slices=4",
     1, nullptr, 0, 0.0, "max-bitrate"},
    {"x264enc", "x264 (CPU)", false, "NV12",
     "tune=zerolatency speed-preset=superfast key-int-max=18000 bframes=0 sliced-threads=true",
     1000},
}};
// O perfil prometido ao aparelho no protocolo. Nos outros, muitos decodificadores seguram quadros à
// espera de uma reordenação que nunca vem.
constexpr const char* kProfile = "video/x-h264,profile=(string){constrained-baseline,baseline}";
constexpr GstClockTime kTrialTimeout = 5 * GST_SECOND;
constexpr Size kTrialSize{1280, 720};

// Um decodificador, na ordem de preferência.
struct DecoderSpec {
    const char* element;
    const char* label;
    bool hardware;
};
constexpr std::array<DecoderSpec, 4> kDecoders{{{"nvh264dec", "NVIDIA NVDEC", true},
                                                {"vah264dec", "VA-API", true},
                                                {"avdec_h264", "FFmpeg (CPU)", false},
                                                {"openh264dec", "OpenH264 (CPU)", false}}};

// De quanto em quanto tempo a captura repete a última imagem. `StillImage` escolhe quais seguem.
constexpr int kRepeatMs = 16;
constexpr std::size_t kMaxInFlight = 32;
// A captura tem passos, e não um prazo, para voltar a andar: num computador engasgado, o prazo
// venceria sem ela ter tido a vez. Já a imagem pedida tem hora, pois os toques esperam por ela.
constexpr Millis kStep{5};
constexpr int kResumeSteps = 400;
constexpr Micros kAnswerLimit{250'000};
// Fechar a captura leva décimos de segundo, mas o elemento do PipeWire só termina quando o portal
// responde, e ele pode estar travado. Passado o limite, ela termina sozinha. Vale insistir quando a
// saída continua em uso: enquanto a captura antiga vive, uma nova não recebe imagem.
constexpr Micros kCloseLimit{10'000'000};
constexpr Micros kHopelessCloseLimit{1'000'000};
// Quadros da câmera à espera do decodificador. Em número, e não em bytes: o que importa é o atraso.
constexpr std::uint64_t kMaxCameraQueue = 8;

const EncoderSpec& specOf(const std::string& element) {
    return *std::ranges::find_if(kEncoders,
                                 [&](const EncoderSpec& spec) { return element == spec.element; });
}

void initialize() {
    static const bool done = [] {
        gst_init(nullptr, nullptr);
        return true;
    }();
    (void)done;
}

// Nulo quando falta um elemento ou um ajuste não existe, com o motivo em `reason`.
GstElement* parse(const std::string& description, std::string& reason) {
    GError* error = nullptr;
    GstElement* pipeline = gst_parse_launch(description.c_str(), &error);
    if (error == nullptr) return pipeline;
    reason = error->message;
    g_error_free(error);
    if (pipeline != nullptr) gst_object_unref(pipeline);
    return nullptr;
}

GstElement* parse(const std::string& description) {
    std::string reason;
    GstElement* pipeline = parse(description, reason);
    if (pipeline == nullptr) log::error("vídeo", "pipeline inválido: {}", reason);
    return pipeline;
}

// Existir não basta: um codec de placa sem driver só falha ao abrir o dispositivo.
bool opens(const char* element) {
    std::string reason;
    GstElement* probe = parse(element, reason);
    if (probe == nullptr) return false;
    const bool ready = gst_element_set_state(probe, GST_STATE_READY) == GST_STATE_CHANGE_SUCCESS;
    gst_element_set_state(probe, GST_STATE_NULL);
    gst_object_unref(probe);
    return ready;
}

GstElement* child(GstElement* pipeline, const char* name) {
    return gst_bin_get_by_name(GST_BIN(pipeline), name);
}

std::string errorText(GstMessage* message) {
    if (message == nullptr) return "sem resposta";
    GError* error = nullptr;
    gst_message_parse_error(message, &error, nullptr);
    std::string text = error->message;
    g_error_free(error);
    return text;
}

// Repassa erros do pipeline sem depender de um laço principal da GLib.
void watchErrors(GstElement* pipeline, const std::function<void()>& failed) {
    GstBus* bus = gst_element_get_bus(pipeline);
    gst_bus_set_sync_handler(
        bus,
        [](GstBus*, GstMessage* message, gpointer context) {
            if (GST_MESSAGE_TYPE(message) == GST_MESSAGE_ERROR) {
                log::error("vídeo", "falha em {}: {}", GST_OBJECT_NAME(message->src),
                           errorText(message));
                (*static_cast<const std::function<void()>*>(context))();
            }
            // Quem descarta libera: uma mensagem retida mantém o pipeline inteiro na memória.
            gst_message_unref(message);
            return GST_BUS_DROP;
        },
        const_cast<std::function<void()>*>(&failed), nullptr);
    gst_object_unref(bus);
}

// Muda o estado em outra thread e espera. Vazio quando já não adianta esperar: o elemento do
// PipeWire insiste por meio minuto em um fluxo que o ambiente acabou de desfazer.
template <class F>
std::optional<GstStateChangeReturn> change(GstElement* element, GstState state, F hopeless) {
    const auto promise = std::make_shared<std::promise<GstStateChangeReturn>>();
    auto answer = promise->get_future();
    std::thread([promise, state, own = static_cast<GstElement*>(gst_object_ref(element))] {
        const GstStateChangeReturn result = gst_element_set_state(own, state);
        gst_object_unref(own);
        promise->set_value(result);
    }).detach();
    while (answer.wait_for(kStep) != std::future_status::ready) {
        if (hopeless()) return std::nullopt;
    }
    return answer.get();
}

void shutdown(GstElement* pipeline) {
    if (pipeline == nullptr) return;
    // Erros durante o desligamento são consequência dele, não uma falha a informar.
    GstBus* bus = gst_element_get_bus(pipeline);
    gst_bus_set_flushing(bus, TRUE);
    gst_object_unref(bus);
    gst_element_set_state(pipeline, GST_STATE_NULL);
    gst_object_unref(pipeline);
}

// Chama a ação em cada quadro que passa pelo ponto. Devolver nulo o descarta.
template <class Self, class F>
void onBuffer(GstElement* element, const char* pad, Self* self, F /*action*/) {
    GstPad* target = gst_element_get_static_pad(element, pad);
    gst_pad_add_probe(
        target, GST_PAD_PROBE_TYPE_BUFFER,
        [](GstPad*, GstPadProbeInfo* info, gpointer context) {
            GstBuffer* kept = F{}(static_cast<Self*>(context), GST_PAD_PROBE_INFO_BUFFER(info));
            if (kept == nullptr) return GST_PAD_PROBE_DROP;
            GST_PAD_PROBE_INFO_DATA(info) = kept;
            return GST_PAD_PROBE_OK;
        },
        self, nullptr);
    gst_object_unref(target);
}

bool sameContent(GstBuffer* left, GstBuffer* right) {
    GstMapInfo map;
    if (!gst_buffer_map(right, &map, GST_MAP_READ)) return false;
    const bool same = gst_buffer_get_size(left) == map.size &&
                      gst_buffer_memcmp(left, 0, map.data, map.size) == 0;
    gst_buffer_unmap(right, &map);
    return same;
}

// O carimbo que acompanha o quadro pelo pipeline é o instante em que ele foi capturado.
GstClockTime toTimestamp(Micros time) {
    return static_cast<GstClockTime>(time.count()) * GST_USECOND;
}
Micros toMicros(GstClockTime timestamp) {
    return Micros{static_cast<Micros::rep>(timestamp / GST_USECOND)};
}

// O protocolo define BT.709 nos dois sentidos. Sem declarar, o padrão mudaria com a resolução e as
// cores mudariam junto com a qualidade.
std::string rawCaps(Size video, const char* format) {
    return std::format(
        "video/x-raw,format={},width={},height={},pixel-aspect-ratio=1/1,colorimetry=bt709", format,
        video.width, video.height);
}

// Duas imagens codificadas com os mesmos ajustes da tela.
std::string sampleFrom(const EncoderSpec& spec) {
    return std::format("videotestsrc num-buffers=2 ! {},framerate=60/1 ! {} {} ! {}",
                       rawCaps(kTrialSize, spec.format), spec.element, spec.properties, kProfile);
}

// Leva o ensaio até o fim. Uma placa pode abrir e ainda assim recusar o formato, o perfil ou os
// ajustes, o que só apareceria na hora de mostrar a imagem.
bool completes(const char* label, const std::string& description) {
    std::string reason;
    GstElement* trial = parse(description, reason);
    if (trial == nullptr) {
        log::debug("vídeo", "sem {}: {}", label, reason);
        return false;
    }
    gst_element_set_state(trial, GST_STATE_PLAYING);
    GstBus* bus = gst_element_get_bus(trial);
    GstMessage* end = gst_bus_timed_pop_filtered(
        bus, kTrialTimeout, static_cast<GstMessageType>(GST_MESSAGE_EOS | GST_MESSAGE_ERROR));
    const bool completed = end != nullptr && GST_MESSAGE_TYPE(end) == GST_MESSAGE_EOS;
    if (!completed) log::warn("vídeo", "{} não serve: {}", label, errorText(end));
    if (end != nullptr) gst_message_unref(end);
    gst_object_unref(bus);
    gst_element_set_state(trial, GST_STATE_NULL);
    gst_object_unref(trial);
    return completed;
}

// Preenche o padrão de cor só quando o vídeo não o informa: alguns aparelhos ignoram o pedido e
// gravam outro.
GstPadProbeReturn completeColor(GstPad* /*pad*/, GstPadProbeInfo* info, gpointer /*context*/) {
    GstEvent* event = GST_PAD_PROBE_INFO_EVENT(info);
    if (GST_EVENT_TYPE(event) != GST_EVENT_CAPS) return GST_PAD_PROBE_OK;
    GstCaps* caps = nullptr;
    gst_event_parse_caps(event, &caps);
    if (gst_structure_has_field(gst_caps_get_structure(caps, 0), "colorimetry")) {
        return GST_PAD_PROBE_OK;
    }
    GstCaps* complete = gst_caps_copy(caps);
    gst_caps_set_simple(complete, "colorimetry", G_TYPE_STRING, "bt709", nullptr);
    GST_PAD_PROBE_INFO_DATA(info) = gst_event_new_caps(complete);
    gst_caps_unref(complete);
    gst_event_unref(event);
    return GST_PAD_PROBE_OK;
}

} // namespace

std::optional<VideoCodec> findEncoder() {
    initialize();
    // Permite forçar um codificador ao investigar problemas em uma máquina específica.
    const char* forced = std::getenv("MULTIDISPLAY_ENCODER");
    for (const EncoderSpec& spec : kEncoders) {
        if (forced != nullptr && std::string_view(forced) != spec.element) continue;
        if (completes(spec.label, sampleFrom(spec) + " ! fakesink")) {
            return VideoCodec{spec.element, spec.label, spec.hardware};
        }
    }
    return std::nullopt;
}

std::optional<VideoCodec> findDecoder(const std::optional<VideoCodec>& encoder) {
    initialize();
    for (const DecoderSpec& spec : kDecoders) {
        const bool works =
            encoder ? completes(spec.label,
                                std::format("{} ! h264parse ! {} ! videoconvert ! {} ! fakesink",
                                            sampleFrom(specOf(encoder->element)), spec.element,
                                            rawCaps(kTrialSize, "I420")))
                    : opens(spec.element);
        if (works) return VideoCodec{spec.element, spec.label, spec.hardware};
    }
    return std::nullopt;
}

// ---- Tela ----

ScreenEncoder::ScreenEncoder(UniqueFd remote, const VideoCodec& codec, Events events)
    : remote_(std::move(remote)), codec_(codec), events_(std::move(events)) {}

ScreenEncoder::Handle ScreenEncoder::start(const std::string& source, const VideoCodec& codec,
                                           const ScreenEncoding& encoding, Events events) {
    initialize();
    // Sem um descritor próprio, o GStreamer juntaria as capturas em uma conexão só, e uma presa
    // seguraria as outras.
    UniqueFd remote = openPipeWire();
    if (source.empty() || !remote.valid()) return nullptr;
    Handle encoder(new ScreenEncoder(std::move(remote), codec, std::move(events)));
    return encoder->build(source, encoding) ? std::move(encoder) : nullptr;
}

void ScreenEncoder::Close::operator()(ScreenEncoder* encoder) const {
    Events events;
    {
        const std::lock_guard lock(encoder->audience_);
        events = std::exchange(encoder->events_, {});
    }
    const bool broken = encoder->broken_;
    const auto promise = std::make_shared<std::promise<void>>();
    const auto closed = promise->get_future();
    std::thread([promise, encoder] {
        delete encoder;
        promise->set_value();
    }).detach();
    const Micros since = SteadyClock::instance().now();
    while (closed.wait_for(kStep) != std::future_status::ready) {
        const bool hopeless = broken || (events.dismissed && events.dismissed());
        const Micros limit = hopeless ? kHopelessCloseLimit : kCloseLimit;
        if (SteadyClock::instance().now() - since < limit) continue;
        log::warn("vídeo", "a captura demora a fechar e vai terminar sozinha");
        return;
    }
}

bool ScreenEncoder::build(const std::string& source, const ScreenEncoding& encoding) {
    const EncoderSpec& spec = specOf(codec_.element);
    frameInterval_ = 1'000'000 / std::max(encoding.fps, 1);
    // Quando a saída some, o PipeWire oferece a fonte padrão, e o aparelho mostraria a webcam da
    // pessoa. Com `dont-fallback`, a captura falha.
    pipeline_ = parse(std::format(
        "pipewiresrc name=source fd={} target-object={} keepalive-time={} "
        "stream-properties=\"screen,node.dont-fallback=(string)true\" "
        "! video/x-raw,width={},height={},max-framerate={}/1 "
        "! queue name=latest leaky=downstream max-size-buffers=1 max-size-bytes=0 max-size-time=0 "
        "! videoconvertscale n-threads=2 "
        "! capsfilter name=scaler caps={} "
        "! capssetter caps=video/x-raw,framerate={}/1 "
        "! {} name=encoder {} "
        "! {} "
        "! h264parse config-interval=-1 "
        "! video/x-h264,stream-format=byte-stream,alignment=au "
        "! appsink name=sink sync=false max-buffers=8",
        remote_.get(), source, kRepeatMs, encoding.display.width, encoding.display.height,
        encoding.fps, rawCaps(encoding.video, spec.format), encoding.fps, spec.element,
        spec.properties, kProfile));
    if (pipeline_ == nullptr) return false;

    source_ = child(pipeline_, "source");
    scaler_ = child(pipeline_, "scaler");
    encoder_ = child(pipeline_, "encoder");
    levelBitrate_ = h264::levelBitrate(encoding.video, encoding.fps);
    setBitrate(encoding.bitrate);
    GstElement* latest = child(pipeline_, "latest");
    // O relógio do PipeWire para quando o ambiente refaz as telas, e a captura seguraria cada
    // quadro até ele alcançar o horário de origem, o que pode levar muitos segundos. Sem relógio, o
    // quadro segue assim que chega.
    gst_pipeline_use_clock(GST_PIPELINE(pipeline_), nullptr);
    onBuffer(source_, "src", this,
             [](ScreenEncoder* self, GstBuffer* buffer) { return self->number(buffer); });
    // Decidir antes da conversão evita gastar CPU com um quadro que não vai sair.
    onBuffer(latest, "src", this, [](ScreenEncoder* self, GstBuffer* buffer) {
        const Micros now = SteadyClock::instance().now();
        if (!self->admit(now, GST_BUFFER_OFFSET(buffer))) return static_cast<GstBuffer*>(nullptr);
        GstBuffer* stamped = gst_buffer_make_writable(buffer);
        GST_BUFFER_PTS(stamped) = toTimestamp(now);
        GST_BUFFER_DTS(stamped) = GST_CLOCK_TIME_NONE;
        return stamped;
    });
    onBuffer(encoder_, "sink", this, [](ScreenEncoder* self, GstBuffer* buffer) {
        self->encodingStarted(toMicros(GST_BUFFER_PTS(buffer)));
        return buffer;
    });
    // Mudar a escala pede nova negociação a todos que vêm antes. A captura atenderia
    // desconectando-se do compositor, o que pausa a imagem e pode até travar.
    GstPad* entry = gst_element_get_static_pad(latest, "src");
    gst_pad_add_probe(
        entry, GST_PAD_PROBE_TYPE_EVENT_UPSTREAM,
        [](GstPad*, GstPadProbeInfo* info, gpointer) {
            const bool renegotiate =
                GST_EVENT_TYPE(GST_PAD_PROBE_INFO_EVENT(info)) == GST_EVENT_RECONFIGURE;
            return renegotiate ? GST_PAD_PROBE_DROP : GST_PAD_PROBE_OK;
        },
        nullptr, nullptr);
    gst_object_unref(entry);
    gst_object_unref(latest);

    GstElement* sink = child(pipeline_, "sink");
    GstAppSinkCallbacks callbacks{};
    callbacks.new_sample = [](GstAppSink* output, gpointer self) {
        static_cast<ScreenEncoder*>(self)->deliver(output);
        return GST_FLOW_OK;
    };
    gst_app_sink_set_callbacks(GST_APP_SINK(sink), &callbacks, this, nullptr);
    gst_object_unref(sink);
    watchErrors(pipeline_, failed_);
    const auto played = change(pipeline_, GST_STATE_PLAYING, [this] { return hopeless(); });
    return played.value_or(GST_STATE_CHANGE_FAILURE) != GST_STATE_CHANGE_FAILURE;
}

ScreenEncoder::~ScreenEncoder() {
    if (source_ != nullptr) gst_object_unref(source_);
    if (scaler_ != nullptr) gst_object_unref(scaler_);
    if (encoder_ != nullptr) gst_object_unref(encoder_);
    shutdown(pipeline_);
    gst_buffer_replace(&before_, nullptr);
}

void ScreenEncoder::fail() {
    broken_ = true;
    const std::lock_guard lock(audience_);
    if (events_.failed) events_.failed();
}

bool ScreenEncoder::congested() {
    const std::lock_guard lock(audience_);
    return !events_.congested || events_.congested();
}

bool ScreenEncoder::hopeless() {
    const std::lock_guard lock(audience_);
    return broken_ || (events_.dismissed && events_.dismissed());
}

bool ScreenEncoder::askRefresh() {
    const std::lock_guard lock(audience_);
    return events_.refreshNeeded && events_.refreshNeeded();
}

// Uma imagem repetida divide a memória com a anterior. Só na saída da captura a comparação é
// segura: depois da fila, que descarta, uma nova poderia ocupar o endereço de outra que já se foi.
GstBuffer* ScreenEncoder::number(GstBuffer* buffer) {
    const Micros now = SteadyClock::instance().now();
    const void* memory = gst_buffer_peek_memory(buffer, 0);
    const bool fresh = std::exchange(imageMemory_, memory) != memory;
    missed_.delivered(now, fresh);
    ++delivered_;
    if (fresh) {
        // Quando nada se perdeu, o pedido traz a mesma imagem, que não precisa ser codificada.
        if (before_ == nullptr || !sameContent(before_, buffer)) ++images_;
        gst_buffer_replace(&before_, nullptr);
        ++arrivals_;
    } else if (missed_.due(now) && askRefresh()) {
        missed_.asked(now);
        gst_buffer_replace(&before_, buffer);
    }
    GstBuffer* numbered = gst_buffer_make_writable(buffer);
    GST_BUFFER_OFFSET(numbered) = images_;
    return numbered;
}

// Decide antes de codificar: imagem nova, ou parada que ainda ganha nitidez, e só se houver vaga.
// Pular aqui custa menos do que gastar processador com um quadro que ficaria na fila.
bool ScreenEncoder::admit(Micros now, std::uint64_t image) {
    const Micros interval{frameInterval_};
    const std::lock_guard lock(mutex_);
    const bool fresh = image != admitted_;
    if (!fresh && !still_.repeatDue(now)) return false;
    if (!limiter_.ready(now, interval) || congested()) return false;
    limiter_.take(now, interval);
    if (fresh) {
        still_.changed(now);
    } else {
        still_.repeated(now);
    }
    admitted_ = image;
    return true;
}

void ScreenEncoder::encodingStarted(Micros captured) {
    const std::lock_guard lock(mutex_);
    if (inFlight_.size() >= kMaxInFlight) inFlight_.erase(inFlight_.begin());
    inFlight_[captured] = SteadyClock::instance().now();
}

void ScreenEncoder::deliver(GstAppSink* sink) {
    GstSample* sample = gst_app_sink_pull_sample(sink);
    if (sample == nullptr) return;
    GstBuffer* buffer = gst_sample_get_buffer(sample);
    const Micros now = SteadyClock::instance().now();
    // Alguns codificadores somam mil horas ao carimbo e descontam no segmento.
    Micros captured = toMicros(gst_segment_to_running_time(
        gst_sample_get_segment(sample), GST_FORMAT_TIME, GST_BUFFER_PTS(buffer)));
    const std::size_t share = bitrate_ / 8 * static_cast<std::uint64_t>(frameInterval_) / 1'000'000;
    {
        const std::lock_guard lock(mutex_);
        still_.encoded(now, gst_buffer_get_size(buffer), share);
        const auto entry = inFlight_.find(captured);
        if (entry != inFlight_.end()) {
            const double spent = static_cast<double>((now - entry->second).count());
            encodeMs_.add(spent / 1000.0);
            load_ = load_ * 0.9 + 0.1 * spent / static_cast<double>(frameInterval_.load());
            inFlight_.erase(inFlight_.begin(), std::next(entry));
        } else {
            captured = now;
        }
    }
    GstMapInfo map;
    if (gst_buffer_map(buffer, &map, GST_MAP_READ)) {
        Bytes data(map.data, map.data + map.size);
        gst_buffer_unmap(buffer, &map);
        const bool keyframe = h264::isKeyframe(data);
        const std::lock_guard lock(audience_);
        if (events_.frame) events_.frame(std::move(data), captured, keyframe);
    }
    gst_sample_unref(sample);
}

void ScreenEncoder::setBitrate(std::uint32_t bps) {
    const EncoderSpec& spec = specOf(codec_.element);
    const double change = std::abs(static_cast<double>(bps) - bitrate_);
    if (bitrate_ != 0 && change < spec.rateStep * bitrate_) return;
    const bool rising = bps > bitrate_;
    bitrate_ = bps;
    const std::uint32_t value = std::max(bps / spec.bitrateDivisor, 1U);
    // A taxa nunca pode passar do teto, nem no instante entre um ajuste e outro.
    if (rising) setCeiling();
    g_object_set(encoder_, "bitrate", value, nullptr);
    if (!rising) setCeiling();
    // Nem toda placa oferece o teto, e nesse caso a propriedade não existe.
    if (spec.burstProperty != nullptr &&
        g_object_class_find_property(G_OBJECT_GET_CLASS(encoder_), spec.burstProperty) != nullptr) {
        g_object_set(encoder_, spec.burstProperty, value * spec.burstMs / 1000, nullptr);
    }
}

// Com o teto abaixo da taxa em uso, o codificador se recusaria a recomeçar no tamanho novo.
void ScreenEncoder::setCeiling() {
    const char* property = specOf(codec_.element).ceilingProperty;
    if (property == nullptr) return;
    g_object_set(encoder_, property, std::max(levelBitrate_, bitrate_ + 1), nullptr);
}

void ScreenEncoder::setVideo(Size video, std::int32_t fps) {
    frameInterval_ = 1'000'000 / std::max(fps, 1);
    levelBitrate_ = h264::levelBitrate(video, fps);
    setCeiling();
    GstCaps* caps = gst_caps_from_string(rawCaps(video, specOf(codec_.element).format).c_str());
    g_object_set(scaler_, "caps", caps, nullptr);
    gst_caps_unref(caps);
    const std::lock_guard lock(mutex_);
    still_.hurry();
}

void ScreenEncoder::forceKeyframe() {
    GstPad* pad = gst_element_get_static_pad(encoder_, "src");
    gst_pad_send_event(pad,
                       gst_video_event_new_upstream_force_key_unit(GST_CLOCK_TIME_NONE, TRUE, 0));
    gst_object_unref(pad);
    const std::lock_guard lock(mutex_);
    still_.hurry();
}

// Parar e retomar só a captura basta: ao retomar, o ambiente redesenha tudo. O resto do pipeline e
// a saída virtual não percebem.
ScreenEncoder::Answer ScreenEncoder::refresh() {
    log::debug("vídeo", "a última imagem pode ter se perdido e foi pedida de novo");
    GstPad* pad = gst_element_get_static_pad(source_, "src");
    const std::uint64_t known = arrivals_;
    std::uint64_t resumed = 0;
    const auto givenUp = [this] { return hopeless(); };
    const auto resume = [&] {
        if (!change(source_, GST_STATE_PAUSED, givenUp)) return false;
        // Parar deixa a captura marcada como interrompida. Em parte das versões 1.6 do PipeWire,
        // como a do Ubuntu 26.04, retomá-la assim é recusado e ainda a trava para sempre.
        GstBaseSrc* base = GST_BASE_SRC(source_);
        GST_BASE_SRC_GET_CLASS(base)->unlock_stop(base);
        if (!change(source_, GST_STATE_PLAYING, givenUp)) return false;
        resumed = delivered_;
        return true;
    };
    const Micros answerBy = SteadyClock::instance().now() + kAnswerLimit;
    bool answering = resume();
    bool flowing = false;
    for (int step = 0; answering && step < kResumeSteps; ++step) {
        // As duas ordens vão tão juntas que a captura às vezes atende à de parar por último.
        if (gst_pad_get_task_state(pad) == GST_TASK_PAUSED) answering = resume();
        std::this_thread::sleep_for(kStep);
        flowing = delivered_ >= resumed + 2; // a primeira ainda pode ser de antes da parada
        if (flowing && (arrivals_ != known || SteadyClock::instance().now() > answerBy)) break;
    }
    gst_object_unref(pad);
    if (!flowing) return Answer::Stalled;
    return arrivals_ != known ? Answer::Image : Answer::Pending;
}

// ---- Câmera ----

std::unique_ptr<CameraDecoder> CameraDecoder::start(const VideoCodec& codec, Size output,
                                                    Frame frame, std::function<void()> failed) {
    initialize();
    std::unique_ptr<CameraDecoder> decoder(new CameraDecoder(std::move(frame), std::move(failed)));
    return decoder->build(codec, output) ? std::move(decoder) : nullptr;
}

bool CameraDecoder::build(const VideoCodec& codec, Size output) {
    // A rotação vem antes da escala para que as margens fiquem na posição final.
    pipeline_ = parse(std::format(
        "appsrc name=source is-live=true format=time do-timestamp=true block=false max-bytes=0 "
        "caps=video/x-h264,stream-format=byte-stream,alignment=au "
        "! h264parse name=parser ! {} ! videoconvert n-threads=2 ! videoflip name=rotator "
        "! videoscale add-borders=true ! {} "
        "! appsink name=sink sync=false max-buffers=2 drop=true",
        codec.element, rawCaps(output, "I420")));
    if (pipeline_ == nullptr) return false;
    GstElement* parser = child(pipeline_, "parser");
    GstPad* parsed = gst_element_get_static_pad(parser, "src");
    gst_pad_add_probe(parsed, GST_PAD_PROBE_TYPE_EVENT_DOWNSTREAM, &completeColor, nullptr,
                      nullptr);
    gst_object_unref(parsed);
    gst_object_unref(parser);
    source_ = child(pipeline_, "source");
    rotator_ = child(pipeline_, "rotator");
    GstElement* sink = child(pipeline_, "sink");
    GstAppSinkCallbacks callbacks{};
    callbacks.new_sample = [](GstAppSink* origin, gpointer context) {
        GstSample* sample = gst_app_sink_pull_sample(origin);
        if (sample == nullptr) return GST_FLOW_EOS;
        GstMapInfo map;
        GstBuffer* buffer = gst_sample_get_buffer(sample);
        if (gst_buffer_map(buffer, &map, GST_MAP_READ)) {
            static_cast<CameraDecoder*>(context)->frame_({map.data, map.size});
            gst_buffer_unmap(buffer, &map);
        }
        gst_sample_unref(sample);
        return GST_FLOW_OK;
    };
    gst_app_sink_set_callbacks(GST_APP_SINK(sink), &callbacks, this, nullptr);
    gst_object_unref(sink);
    watchErrors(pipeline_, failed_);
    return gst_element_set_state(pipeline_, GST_STATE_PLAYING) != GST_STATE_CHANGE_FAILURE;
}

CameraDecoder::~CameraDecoder() {
    if (source_ != nullptr) gst_object_unref(source_);
    if (rotator_ != nullptr) gst_object_unref(rotator_);
    shutdown(pipeline_);
}

bool CameraDecoder::push(BytesView annexB) {
    if (gst_app_src_get_current_level_buffers(GST_APP_SRC(source_)) >= kMaxCameraQueue) {
        return false;
    }
    GstBuffer* buffer = gst_buffer_new_memdup(annexB.data(), annexB.size());
    return gst_app_src_push_buffer(GST_APP_SRC(source_), buffer) == GST_FLOW_OK;
}

void CameraDecoder::setRotation(Rotation rotation) {
    // Os quatro primeiros valores de GstVideoOrientationMethod são as rotações horárias.
    g_object_set(rotator_, "video-direction", static_cast<int>(rotation), nullptr);
}

} // namespace md
