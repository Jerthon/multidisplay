// Os retornos process() rodam na thread de som do PipeWire e não podem esperar por ninguém.
#include "md/linux/pipewire_nodes.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <cstring>
#include <mutex>
#include <utility>
#include <vector>

#include <pipewire/impl-module.h>
#include <pipewire/pipewire.h>
#include <spa/param/audio/format-utils.h>
#include <spa/param/video/format-utils.h>

#include "md/core/clock.hpp"
#include "md/core/log.hpp"
#include "md/media/beeps.hpp"
#include "md/media/opus_codec.hpp"
#include "md/system/test_tone.hpp"

namespace md {

struct PipeWireHost::Impl {
    pw_thread_loop* loop = nullptr;
    pw_context* context = nullptr;
    pw_core* core = nullptr;
    spa_hook listener{};
    std::atomic<bool> alive{true};
};

namespace {

constexpr Micros kListWait{2'000'000};

// A biblioteca precisa disto uma vez, antes de tudo.
void initialize() {
    static std::once_flag once;
    std::call_once(once, [] { pw_init(nullptr, nullptr); });
}

// Por padrão, a prioridade da thread de som é pedida ao portal, e fechar a conexão espera por ele:
// travado, levaria o agente junto.
pw_context* newContext(pw_loop* loop) {
    return pw_context_new(loop, pw_properties_new("module.rt", "false", nullptr), 0);
}

// Conexão breve, atendida pela própria thread que a abre.
struct Visit {
    Visit() {
        initialize();
        loop = pw_loop_new(nullptr);
        context = newContext(loop);
        if (context != nullptr) core = pw_context_connect(context, nullptr, 0);
    }
    ~Visit() {
        if (context != nullptr) pw_context_destroy(context);
        pw_loop_destroy(loop);
    }
    Visit(const Visit&) = delete;
    Visit& operator=(const Visit&) = delete;

    pw_loop* loop = nullptr;
    pw_context* context = nullptr;
    pw_core* core = nullptr;
};

// Trava a thread de controle do PipeWire enquanto um dispositivo é criado ou destruído.
class LoopLock {
  public:
    explicit LoopLock(PipeWireHost& host) : loop_(host.impl().loop) { pw_thread_loop_lock(loop_); }
    ~LoopLock() { pw_thread_loop_unlock(loop_); }
    LoopLock(const LoopLock&) = delete;
    LoopLock& operator=(const LoopLock&) = delete;

  private:
    pw_thread_loop* loop_;
};

// Parte comum aos três dispositivos: um nó do PipeWire com seu retorno de chamada.
class Node {
  public:
    explicit Node(std::shared_ptr<PipeWireHost> host) : host_(std::move(host)) {}
    ~Node() { close(); }
    Node(const Node&) = delete;
    Node& operator=(const Node&) = delete;

    [[nodiscard]] PipeWireHost& host() const { return *host_; }
    [[nodiscard]] pw_stream* stream() const { return stream_; }

    [[nodiscard]] bool open(pw_properties* properties, const pw_stream_events& events,
                            void* context, spa_direction direction, int flags,
                            const spa_pod** formats, std::uint32_t count) {
        const LoopLock lock(*host_);
        stream_ = pw_stream_new(host_->impl().core, "MultiDisplay", properties);
        if (stream_ == nullptr) return false;
        pw_stream_add_listener(stream_, &listener_, &events, context);
        const int result = pw_stream_connect(stream_, direction, PW_ID_ANY,
                                             static_cast<pw_stream_flags>(flags), formats, count);
        if (result < 0)
            log::error("pipewire", "não criou o dispositivo: {}", std::strerror(-result));
        return result >= 0;
    }

    void close() {
        const LoopLock lock(*host_);
        if (stream_ == nullptr) return;
        // A thread do som não usa a trava, e lê o ponteiro até o PipeWire pará-la.
        pw_stream_destroy(stream_);
        stream_ = nullptr;
    }

  private:
    std::shared_ptr<PipeWireHost> host_;
    pw_stream* stream_ = nullptr;
    spa_hook listener_{};
};

bool openAudio(Node& node, const pw_stream_events& events, void* context, spa_direction direction,
               const char* mediaClass, const DeviceName& name, int channels) {
    pw_properties* properties = pw_properties_new(
        PW_KEY_MEDIA_TYPE, "Audio", PW_KEY_MEDIA_CLASS, mediaClass, PW_KEY_NODE_NAME,
        name.node.c_str(), PW_KEY_NODE_DESCRIPTION, name.label.c_str(),
        // Como em uma caixa Bluetooth, há um aparelho de verdade na outra ponta. O ícone de som do
        // KDE esconde os que se dizem virtuais.
        PW_KEY_NODE_VIRTUAL, "false",
        // Blocos de 10 ms, iguais aos do Opus.
        PW_KEY_NODE_LATENCY, "480/48000",
        // Abaixo de qualquer placa real: conectar o aparelho não troca o dispositivo padrão.
        PW_KEY_PRIORITY_SESSION, "100", PW_KEY_PRIORITY_DRIVER, "100", nullptr);
    std::array<std::uint8_t, 1024> storage{};
    spa_pod_builder builder = SPA_POD_BUILDER_INIT(storage.data(), storage.size());
    spa_audio_info_raw info{};
    info.format = SPA_AUDIO_FORMAT_F32;
    info.rate = kSampleRate;
    info.channels = static_cast<std::uint32_t>(channels);
    info.position[0] = channels == 1 ? SPA_AUDIO_CHANNEL_MONO : SPA_AUDIO_CHANNEL_FL;
    info.position[1] = SPA_AUDIO_CHANNEL_FR;
    const spa_pod* format = spa_format_audio_raw_build(&builder, SPA_PARAM_EnumFormat, &info);
    return node.open(properties, events, context, direction,
                     PW_STREAM_FLAG_MAP_BUFFERS | PW_STREAM_FLAG_RT_PROCESS, &format, 1);
}

} // namespace

PipeWireHost::PipeWireHost() : impl_(std::make_unique<Impl>()) {}

std::shared_ptr<PipeWireHost> PipeWireHost::connect() {
    initialize();
    std::shared_ptr<PipeWireHost> host(new PipeWireHost());
    Impl& impl = *host->impl_;
    const spa_dict_item whenRunning = SPA_DICT_ITEM_INIT("thread-loop.start-signal", "true");
    const spa_dict options = SPA_DICT_INIT(&whenRunning, 1);
    impl.loop = pw_thread_loop_new("md-pipewire", &options);
    impl.context = newContext(pw_thread_loop_get_loop(impl.loop));
    if (impl.context == nullptr) return nullptr;
    impl.core = pw_context_connect(impl.context, nullptr, 0);
    if (impl.core == nullptr) return nullptr;
    static const pw_core_events events = [] {
        pw_core_events value{};
        value.version = PW_VERSION_CORE_EVENTS;
        value.error = [](void* context, std::uint32_t id, int, int result, const char*) {
            if (id == PW_ID_CORE && result == -EPIPE) static_cast<Impl*>(context)->alive = false;
        };
        return value;
    }();
    pw_core_add_listener(impl.core, &impl.listener, &events, &impl);
    // O RTKit, a quem o portal repassaria o pedido de prioridade, atende direto.
    pw_context_load_module(impl.context, "libpipewire-module-rt", "{ rtportal.enabled = false }",
                           nullptr);
    // Antes do PipeWire 1.6.12, uma thread desligada enquanto ainda começa pode perder o aviso, e
    // quem a espera fica preso para sempre.
    const LoopLock lock(*host);
    if (pw_thread_loop_start(impl.loop) != 0) return nullptr;
    pw_thread_loop_wait(impl.loop);
    return host;
}

bool PipeWireHost::alive() const {
    return impl_->alive;
}

PipeWireHost::~PipeWireHost() {
    if (impl_->loop == nullptr) return;
    pw_thread_loop_stop(impl_->loop);
    if (impl_->core != nullptr) pw_core_disconnect(impl_->core);
    if (impl_->context != nullptr) pw_context_destroy(impl_->context);
    pw_thread_loop_destroy(impl_->loop);
}

UniqueFd openPipeWire() {
    const Visit visit;
    // Quem recebe o descritor se apresenta ao servidor por conta própria.
    return visit.core != nullptr ? UniqueFd(pw_core_steal_fd(visit.core)) : UniqueFd();
}

std::string serialOf(std::uint32_t node) {
    // Antes da conexão, que ainda solta estes ouvintes ao fechar.
    struct Search {
        std::uint32_t node;
        std::string serial;
        bool over = false;
        spa_hook answered{};
        spa_hook listed{};
    } search{.node = node, .serial = {}};
    const Visit visit;
    if (visit.core == nullptr) return {};
    static const pw_core_events answers = [] {
        pw_core_events value{};
        value.version = PW_VERSION_CORE_EVENTS;
        value.done = [](void* context, std::uint32_t id, int) {
            if (id == PW_ID_CORE) static_cast<Search*>(context)->over = true;
        };
        value.error = [](void* context, std::uint32_t, int, int, const char*) {
            static_cast<Search*>(context)->over = true;
        };
        return value;
    }();
    static const pw_registry_events listing = [] {
        pw_registry_events value{};
        value.version = PW_VERSION_REGISTRY_EVENTS;
        value.global = [](void* context, std::uint32_t id, std::uint32_t, const char*,
                          std::uint32_t, const spa_dict* properties) {
            auto& self = *static_cast<Search*>(context);
            if (id != self.node) return;
            const char* serial = spa_dict_lookup(properties, PW_KEY_OBJECT_SERIAL);
            if (serial != nullptr) self.serial = serial;
        };
        return value;
    }();
    pw_core_add_listener(visit.core, &search.answered, &answers, &search);
    pw_registry* registry = pw_core_get_registry(visit.core, PW_VERSION_REGISTRY, 0);
    pw_registry_add_listener(registry, &search.listed, &listing, &search);
    // A resposta a este pedido só vem depois da lista inteira.
    pw_core_sync(visit.core, PW_ID_CORE, 0);
    const Micros deadline = SteadyClock::instance().now() + kListWait;
    pw_loop_enter(visit.loop);
    while (!search.over && SteadyClock::instance().now() < deadline) {
        pw_loop_iterate(visit.loop, 100);
    }
    pw_loop_leave(visit.loop);
    pw_proxy_destroy(reinterpret_cast<pw_proxy*>(registry));
    return search.serial;
}

// ---- Alto-falantes ----

struct VirtualSpeakers::Impl {
    Impl(std::shared_ptr<PipeWireHost> host, Sink callback)
        : sink(std::move(callback)), node(std::move(host)) {}

    static void process(void* context) {
        auto& self = *static_cast<Impl*>(context);
        pw_buffer* buffer = pw_stream_dequeue_buffer(self.node.stream());
        if (buffer == nullptr) return;
        const spa_data& data = buffer->buffer->datas[0];
        if (data.data != nullptr) {
            const std::uint32_t offset = std::min(data.chunk->offset, data.maxsize);
            const std::uint32_t size = std::min(data.chunk->size, data.maxsize - offset);
            const auto* samples = reinterpret_cast<const float*>(
                static_cast<const std::uint8_t*>(data.data) + offset);
            self.sink({samples, size / (2 * sizeof(float)) * 2});
        }
        pw_stream_queue_buffer(self.node.stream(), buffer);
    }

    const Sink sink;
    Node node; // por último: destruído antes do que os retornos usam
};

VirtualSpeakers::VirtualSpeakers(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
VirtualSpeakers::~VirtualSpeakers() = default;

std::unique_ptr<VirtualSpeakers> VirtualSpeakers::create(std::shared_ptr<PipeWireHost> host,
                                                         const DeviceName& name, Sink sink) {
    static const pw_stream_events events = [] {
        pw_stream_events value{};
        value.version = PW_VERSION_STREAM_EVENTS;
        value.process = Impl::process;
        return value;
    }();
    auto impl = std::make_unique<Impl>(std::move(host), std::move(sink));
    if (!openAudio(impl->node, events, impl.get(), PW_DIRECTION_INPUT, "Audio/Sink", name, 2)) {
        return nullptr;
    }
    return std::unique_ptr<VirtualSpeakers>(new VirtualSpeakers(std::move(impl)));
}

// ---- Microfone ----

struct VirtualMicrophone::Impl {
    Impl(std::shared_ptr<PipeWireHost> host, Source callback)
        : source(std::move(callback)), node(std::move(host)) {}

    static void process(void* context) {
        auto& self = *static_cast<Impl*>(context);
        pw_buffer* buffer = pw_stream_dequeue_buffer(self.node.stream());
        if (buffer == nullptr) return;
        spa_data& data = buffer->buffer->datas[0];
        if (data.data != nullptr) {
            std::uint32_t frames = data.maxsize / sizeof(float);
            if (buffer->requested > 0) {
                frames = std::min(frames, static_cast<std::uint32_t>(buffer->requested));
            }
            self.source({static_cast<float*>(data.data), frames});
            data.chunk->offset = 0;
            data.chunk->stride = sizeof(float);
            data.chunk->size = frames * sizeof(float);
        }
        pw_stream_queue_buffer(self.node.stream(), buffer);
    }

    const Source source;
    Node node;
};

VirtualMicrophone::VirtualMicrophone(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
VirtualMicrophone::~VirtualMicrophone() = default;

std::unique_ptr<VirtualMicrophone> VirtualMicrophone::create(std::shared_ptr<PipeWireHost> host,
                                                             const DeviceName& name,
                                                             Source source) {
    static const pw_stream_events events = [] {
        pw_stream_events value{};
        value.version = PW_VERSION_STREAM_EVENTS;
        value.process = Impl::process;
        return value;
    }();
    auto impl = std::make_unique<Impl>(std::move(host), std::move(source));
    if (!openAudio(impl->node, events, impl.get(), PW_DIRECTION_OUTPUT, "Audio/Source", name, 1)) {
        return nullptr;
    }
    return std::unique_ptr<VirtualMicrophone>(new VirtualMicrophone(std::move(impl)));
}

// ---- Câmera ----

namespace {

constexpr std::size_t kPixels =
    static_cast<std::size_t>(VirtualCamera::kSize.width) * VirtualCamera::kSize.height;
constexpr std::size_t kI420Size = kPixels * 3 / 2;

// Azul-marinho da marca em BT.709 limitado. Deixa claro que a câmera existe, mas está desligada.
void fillNeutral(std::vector<std::uint8_t>& i420) {
    i420.resize(kI420Size);
    const auto luma = i420.begin() + static_cast<std::ptrdiff_t>(kPixels);
    const auto chroma = luma + static_cast<std::ptrdiff_t>(kPixels / 4);
    std::fill(i420.begin(), luma, std::uint8_t{36});
    std::fill(luma, chroma, std::uint8_t{144});
    std::fill(chroma, i420.end(), std::uint8_t{120});
}

// Escreve o quadro no formato que o programa pediu. Devolve o passo da primeira linha.
std::int32_t writeFrame(spa_video_format format, const std::vector<std::uint8_t>& i420,
                        std::uint8_t* out) {
    const std::size_t width = VirtualCamera::kSize.width;
    const std::size_t height = VirtualCamera::kSize.height;
    const std::uint8_t* y = i420.data();
    const std::uint8_t* u = y + kPixels;
    const std::uint8_t* v = u + kPixels / 4;
    if (format == SPA_VIDEO_FORMAT_YUY2) {
        for (std::size_t row = 0; row < height; ++row) {
            const std::uint8_t* lineY = y + row * width;
            const std::uint8_t* lineU = u + row / 2 * (width / 2);
            const std::uint8_t* lineV = v + row / 2 * (width / 2);
            for (std::size_t x = 0; x < width / 2; ++x) {
                *out++ = lineY[x * 2];
                *out++ = lineU[x];
                *out++ = lineY[x * 2 + 1];
                *out++ = lineV[x];
            }
        }
        return static_cast<std::int32_t>(width * 2);
    }
    if (format == SPA_VIDEO_FORMAT_NV12) {
        std::memcpy(out, y, kPixels);
        out += kPixels;
        for (std::size_t i = 0; i < kPixels / 4; ++i) {
            *out++ = u[i];
            *out++ = v[i];
        }
    } else {
        std::memcpy(out, y, kI420Size);
    }
    return static_cast<std::int32_t>(width);
}

std::size_t frameSize(spa_video_format format) {
    return format == SPA_VIDEO_FORMAT_YUY2 ? kPixels * 2 : kI420Size;
}

} // namespace

struct VirtualCamera::Impl {
    explicit Impl(std::shared_ptr<PipeWireHost> host) : node(std::move(host)) {
        fillNeutral(frame);
    }
    ~Impl() {
        // Fechar o nó ainda avisa a mudança de estado, que mexe no temporizador, e o temporizador
        // aciona o nó. Sob a mesma trava, nenhum dos dois encontra o outro já destruído.
        const LoopLock lock(node.host());
        node.close();
        if (timer != nullptr) pw_loop_destroy_source(loop(), timer);
    }
    [[nodiscard]] pw_loop* loop() const { return pw_thread_loop_get_loop(node.host().impl().loop); }

    // A câmera marca o próprio ritmo: sem placa real, ninguém mais faria o grafo andar.
    static void tick(void* context, std::uint64_t /*expirations*/) {
        pw_stream_trigger_process(static_cast<Impl*>(context)->node.stream());
    }

    static void stateChanged(void* context, pw_stream_state /*old*/, pw_stream_state state,
                             const char* /*error*/) {
        auto& self = *static_cast<Impl*>(context);
        const bool streaming = state == PW_STREAM_STATE_STREAMING;
        self.streaming = streaming;
        timespec first{0, streaming ? 1 : 0};
        timespec interval{0, streaming ? kInterval : 0};
        pw_loop_update_timer(self.loop(), self.timer, &first, &interval, false);
    }

    static void paramChanged(void* context, std::uint32_t id, const spa_pod* param) {
        if (param == nullptr || id != SPA_PARAM_Format) return;
        auto& self = *static_cast<Impl*>(context);
        spa_video_info_raw info{};
        spa_format_video_raw_parse(param, &info);
        self.format = info.format;
        std::array<std::uint8_t, 512> storage{};
        spa_pod_builder builder = SPA_POD_BUILDER_INIT(storage.data(), storage.size());
        const int size = static_cast<int>(frameSize(info.format));
        const int stride = info.format == SPA_VIDEO_FORMAT_YUY2 ? kSize.width * 2 : kSize.width;
        const auto* buffers = static_cast<const spa_pod*>(spa_pod_builder_add_object(
            &builder, SPA_TYPE_OBJECT_ParamBuffers, SPA_PARAM_Buffers, SPA_PARAM_BUFFERS_buffers,
            SPA_POD_CHOICE_RANGE_Int(4, 2, 8), SPA_PARAM_BUFFERS_blocks, SPA_POD_Int(1),
            SPA_PARAM_BUFFERS_size, SPA_POD_Int(size), SPA_PARAM_BUFFERS_stride,
            SPA_POD_Int(stride)));
        const auto* header = static_cast<const spa_pod*>(
            spa_pod_builder_add_object(&builder, SPA_TYPE_OBJECT_ParamMeta, SPA_PARAM_Meta,
                                       SPA_PARAM_META_type, SPA_POD_Id(SPA_META_Header),
                                       SPA_PARAM_META_size, SPA_POD_Int(sizeof(spa_meta_header))));
        std::array params{buffers, header};
        pw_stream_update_params(self.node.stream(), params.data(), params.size());
    }

    static void process(void* context) {
        auto& self = *static_cast<Impl*>(context);
        pw_buffer* buffer = pw_stream_dequeue_buffer(self.node.stream());
        if (buffer == nullptr) return;
        spa_data& data = buffer->buffer->datas[0];
        const std::size_t size = frameSize(self.format);
        if (data.data != nullptr && data.maxsize >= size) {
            const std::lock_guard lock(self.mutex);
            data.chunk->stride =
                writeFrame(self.format, self.frame, static_cast<std::uint8_t*>(data.data));
            data.chunk->offset = 0;
            data.chunk->size = static_cast<std::uint32_t>(size);
        }
        // Sem a hora, o programa que mostra cada imagem na sua hora pararia na primeira, como uma
        // foto. Ela vai só aqui: mexer no relógio do grafo faria o PipeWire refazer a ligação no meio
        // da leitura.
        auto* header = static_cast<spa_meta_header*>(
            spa_buffer_find_meta_data(buffer->buffer, SPA_META_Header, sizeof(spa_meta_header)));
        if (header != nullptr) {
            const auto now = static_cast<std::int64_t>(pw_stream_get_nsec(self.node.stream()));
            *header = {0, 0, now, 0, self.sequence++};
        }
        pw_stream_queue_buffer(self.node.stream(), buffer);
    }

    static constexpr long kInterval = 1'000'000'000L / kFps; // em nanossegundos

    std::mutex mutex;
    std::vector<std::uint8_t> frame;
    std::atomic<bool> streaming{false};
    spa_video_format format = SPA_VIDEO_FORMAT_I420;
    spa_source* timer = nullptr;
    std::uint64_t sequence = 0;
    Node node;
};

VirtualCamera::VirtualCamera(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
VirtualCamera::~VirtualCamera() = default;

std::unique_ptr<VirtualCamera> VirtualCamera::create(std::shared_ptr<PipeWireHost> host,
                                                     const DeviceName& name) {
    static const pw_stream_events events = [] {
        pw_stream_events value{};
        value.version = PW_VERSION_STREAM_EVENTS;
        value.state_changed = Impl::stateChanged;
        value.param_changed = Impl::paramChanged;
        value.process = Impl::process;
        return value;
    }();
    auto impl = std::make_unique<Impl>(std::move(host));
    {
        const LoopLock lock(impl->node.host());
        impl->timer = pw_loop_add_timer(impl->loop(), Impl::tick, impl.get());
    }
    pw_properties* properties =
        pw_properties_new(PW_KEY_MEDIA_TYPE, "Video", PW_KEY_MEDIA_CLASS, "Video/Source",
                          PW_KEY_MEDIA_ROLE, "Camera", PW_KEY_NODE_NAME, name.node.c_str(),
                          PW_KEY_NODE_DESCRIPTION, name.label.c_str(), PW_KEY_NODE_VIRTUAL, "true",
                          // Uma webcam real continua sendo a preferida dos programas.
                          PW_KEY_PRIORITY_SESSION, "100", nullptr);
    std::array<std::uint8_t, 1024> storage{};
    spa_pod_builder builder = SPA_POD_BUILDER_INIT(storage.data(), storage.size());
    // Uma oferta para cada formato: os navegadores, e os programas feitos com eles, deixam fora da
    // lista a câmera que oferece vários de uma vez.
    std::array<const spa_pod*, 3> offers{};
    std::ranges::transform(
        std::array{SPA_VIDEO_FORMAT_YUY2, SPA_VIDEO_FORMAT_NV12, SPA_VIDEO_FORMAT_I420},
        offers.begin(), [&](spa_video_format format) {
            spa_video_info_raw info{};
            info.format = format;
            info.size = {static_cast<std::uint32_t>(kSize.width),
                         static_cast<std::uint32_t>(kSize.height)};
            info.framerate = {kFps, 1};
            return spa_format_video_raw_build(&builder, SPA_PARAM_EnumFormat, &info);
        });
    if (!impl->node.open(properties, events, impl.get(), PW_DIRECTION_OUTPUT,
                         PW_STREAM_FLAG_MAP_BUFFERS | PW_STREAM_FLAG_DRIVER, offers.data(),
                         offers.size())) {
        return nullptr;
    }
    return std::unique_ptr<VirtualCamera>(new VirtualCamera(std::move(impl)));
}

std::span<const std::uint8_t> VirtualCamera::neutralFrame() {
    static const std::vector<std::uint8_t> frame = [] {
        std::vector<std::uint8_t> value;
        fillNeutral(value);
        return value;
    }();
    return frame;
}

void VirtualCamera::show(std::span<const std::uint8_t> i420) {
    if (i420.size() < kI420Size) return;
    const std::lock_guard lock(impl_->mutex);
    std::copy_n(i420.begin(), kI420Size, impl_->frame.begin());
}

void VirtualCamera::clear() {
    const std::lock_guard lock(impl_->mutex);
    fillNeutral(impl_->frame);
}

bool VirtualCamera::inUse() const {
    return impl_->streaming;
}

// ---- Tom de teste ----

struct TestTone::Impl {
    explicit Impl(std::shared_ptr<PipeWireHost> host) : node(std::move(host)) {}

    static void process(void* context) {
        auto& self = *static_cast<Impl*>(context);
        pw_buffer* buffer = pw_stream_dequeue_buffer(self.node.stream());
        if (buffer == nullptr) return;
        spa_data& data = buffer->buffer->datas[0];
        if (data.data != nullptr) {
            std::size_t frames = data.maxsize / (2 * sizeof(float));
            if (buffer->requested > 0) frames = std::min<std::size_t>(frames, buffer->requested);
            auto* out = static_cast<float*>(data.data);
            for (std::size_t i = 0; i < frames; ++i, ++self.position) {
                const float value = beepAt(self.position);
                *out++ = value;
                *out++ = value;
            }
            data.chunk->offset = 0;
            data.chunk->stride = 2 * sizeof(float);
            data.chunk->size = static_cast<std::uint32_t>(frames * 2 * sizeof(float));
        }
        pw_stream_queue_buffer(self.node.stream(), buffer);
    }

    std::size_t position = 0;
    Node node;
};

TestTone::TestTone(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
TestTone::~TestTone() = default;

std::unique_ptr<TestTone> TestTone::play(const std::string& speakers) {
    auto host = PipeWireHost::connect();
    if (!host) return nullptr;
    static const pw_stream_events events = [] {
        pw_stream_events value{};
        value.version = PW_VERSION_STREAM_EVENTS;
        value.process = Impl::process;
        return value;
    }();
    auto impl = std::make_unique<Impl>(std::move(host));
    // Sem DONT_RECONNECT o som iria para a caixa do computador se a saída virtual sumisse.
    pw_properties* properties = pw_properties_new(
        PW_KEY_MEDIA_TYPE, "Audio", PW_KEY_MEDIA_CATEGORY, "Playback", PW_KEY_NODE_NAME,
        "multidisplay.test", PW_KEY_NODE_DESCRIPTION, "MultiDisplay: teste de som",
        PW_KEY_TARGET_OBJECT, speakers.c_str(), PW_KEY_NODE_DONT_RECONNECT, "true", nullptr);
    std::array<std::uint8_t, 1024> storage{};
    spa_pod_builder builder = SPA_POD_BUILDER_INIT(storage.data(), storage.size());
    spa_audio_info_raw info{};
    info.format = SPA_AUDIO_FORMAT_F32;
    info.rate = kSampleRate;
    info.channels = 2;
    info.position[0] = SPA_AUDIO_CHANNEL_FL;
    info.position[1] = SPA_AUDIO_CHANNEL_FR;
    const spa_pod* format = spa_format_audio_raw_build(&builder, SPA_PARAM_EnumFormat, &info);
    if (!impl->node.open(properties, events, impl.get(), PW_DIRECTION_OUTPUT,
                         PW_STREAM_FLAG_AUTOCONNECT | PW_STREAM_FLAG_MAP_BUFFERS |
                             PW_STREAM_FLAG_RT_PROCESS,
                         &format, 1)) {
        return nullptr;
    }
    return std::unique_ptr<TestTone>(new TestTone(std::move(impl)));
}

} // namespace md
