#include "screen_player.hpp"

#include <algorithm>
#include <cstring>
#include <utility>

#include "md/core/clock.hpp"
#include "md/core/log.hpp"
#include "md/media/h264.hpp"

namespace md::android {
namespace {

constexpr const char* kMime = "video/avc";
// 100 ms a 60 quadros por segundo. Atraso maior não se recupera: é melhor recomeçar.
constexpr std::size_t kMaxQueued = 6;
constexpr Micros kRequestInterval{300'000};
// Espera por um quadro pronto. Limita também a demora para notar uma entrada livre.
constexpr Micros kPollInterval{5'000};
// Um decodificador são devolve a entrada em milissegundos. Um que passe este tempo com todas elas,
// sem nada entregar, travou e não volta sozinho.
constexpr Micros kStuck{2'000'000};
// Um pouco mais devagar que o painel, para que a fila dele só possa diminuir.
constexpr double kPanelMargin = 1.005;
// Chaves e valores de MediaFormat que o NDK não nomeia, ou só nomeia em versões novas do Android.
// Um decodificador que não conhece a chave a ignora.
constexpr const char* kFirstParameters = "csd-0";
constexpr const char* kSecondParameters = "csd-1";
constexpr const char* kPriority = "priority";
constexpr const char* kOperatingRate = "operating-rate";
constexpr const char* kLowLatency = "low-latency";
constexpr const char* kMediaTekLowLatency = "vdec-lowlatency";
constexpr const char* kColorStandard = "color-standard";
constexpr const char* kColorRange = "color-range";
constexpr const char* kColorTransfer = "color-transfer";
constexpr std::int32_t kStandardBt709 = 1;
constexpr std::int32_t kRangeLimited = 2;
constexpr std::int32_t kTransferSdr = 3;

struct FormatRelease {
    void operator()(AMediaFormat* format) const { AMediaFormat_delete(format); }
};

Micros now() {
    return SteadyClock::instance().now();
}

Bytes parametersOf(BytesView frame) {
    Bytes parameters;
    h264::forEachNal(frame, [&](BytesView nal) {
        if (h264::nalType(nal[0]) == h264::kSps) parameters.assign(nal.begin(), nal.end());
    });
    return parameters;
}

} // namespace

ScreenPlayer::ScreenPlayer(Hooks hooks) : hooks_(std::move(hooks)), thread_([this] { run(); }) {}

ScreenPlayer::~ScreenPlayer() {
    {
        const std::lock_guard lock(mutex_);
        stopping_ = true;
    }
    changed_.notify_all();
    thread_.join();
}

void ScreenPlayer::setDecoder(std::string name) {
    const std::lock_guard lock(mutex_);
    decoder_ = std::move(name);
}

// Só volta depois que o decodificador largou a superfície: o Android a destrói em seguida.
void ScreenPlayer::setWindow(WindowRef window) {
    bool expecting = false;
    {
        std::unique_lock lock(mutex_);
        WindowRef old = std::exchange(window_, std::move(window));
        frames_.clear();
        waitingKeyframe_ = true;
        expecting = window_ && active_;
        const std::uint64_t ticket = ++resetsWanted_;
        changed_.notify_all();
        released_.wait(lock, [&] { return resetsDone_ >= ticket; });
    }
    hide();
    if (expecting) requestKeyframe();
}

void ScreenPlayer::configure(const msg::ScreenConfig& config) {
    bool reshaped = false;
    {
        const std::lock_guard lock(mutex_);
        reshaped = display_ != config.display;
        display_ = config.display;
        video_ = config.video;
        fps_ = config.fps;
        active_ = true;
        waitingKeyframe_ = true;
        frames_.clear();
        ++resetsWanted_;
    }
    changed_.notify_all();
    // Quando muda só a qualidade, a última imagem continua até a próxima chegar.
    if (reshaped) hide();
}

void ScreenPlayer::stop() {
    {
        const std::lock_guard lock(mutex_);
        active_ = false;
        display_ = {};
        frames_.clear();
        ++resetsWanted_;
    }
    changed_.notify_all();
    hide();
}

void ScreenPlayer::push(Message&& frame) {
    bool lost = false;
    {
        const std::lock_guard lock(mutex_);
        if (!active_ || !window_) return;
        const bool restart = frame.keyframe && h264::startsSequence(frame.payload);
        if (restart) {
            // Um quadro completo dispensa tudo o que ainda não foi decodificado.
            frames_.clear();
            waitingKeyframe_ = false;
        } else if (frames_.size() >= kMaxQueued) {
            frames_.clear();
            waitingKeyframe_ = true;
        }
        lost = waitingKeyframe_;
        if (!lost) frames_.push_back(std::move(frame));
    }
    if (lost) {
        requestKeyframe();
    } else {
        changed_.notify_all();
    }
}

void ScreenPlayer::requestKeyframe() {
    Micros::rep last = lastRequest_;
    const Micros::rep current = now().count();
    if (current - last < kRequestInterval.count()) return;
    if (lastRequest_.compare_exchange_strong(last, current)) hooks_.keyframeNeeded();
}

void ScreenPlayer::announce(Picture picture) {
    if (std::exchange(picture_, picture) != picture) hooks_.picture(picture);
}

void ScreenPlayer::hide(Picture picture) {
    const std::lock_guard lock(pictureMutex_);
    announce(picture);
}

void ScreenPlayer::reveal() {
    const std::lock_guard lock(pictureMutex_);
    {
        // Um quadro antigo, terminado enquanto a tela era desligada, não pode reaparecer.
        const std::lock_guard state(mutex_);
        if (!active_ || resetsDone_ != resetsWanted_) return;
    }
    announce(Picture::Visible);
}

// ---- Thread de decodificação ----

bool ScreenPlayer::ready() const {
    if (stopping_ || resetsDone_ != resetsWanted_ || !outputs_.empty()) return true;
    if (frames_.empty()) return false;
    return codec_ ? !inputs_.empty() : window_ != nullptr;
}

void ScreenPlayer::run() {
    std::unique_lock lock(mutex_);
    while (true) {
        if (held_) {
            changed_.wait_for(lock, panel_.opens(pace_) - now(), [this] { return ready(); });
        } else if (codec_ && inputs_.empty()) {
            const bool answered = changed_.wait_for(lock, kStuck, [this] { return ready(); });
            if (!answered && inputs_.empty()) {
                lock.unlock();
                onError(codec_.get(), this, AMEDIA_ERROR_UNKNOWN, 0, nullptr);
                lock.lock();
            }
        } else {
            changed_.wait(lock, [this] { return ready(); });
        }
        if (stopping_ || resetsDone_ != resetsWanted_) {
            const std::uint64_t reset = resetsWanted_;
            closeCodec(lock);
            resetsDone_ = reset;
            released_.notify_all();
            if (stopping_) return;
            continue;
        }
        if (!outputs_.empty() || (held_ && panel_.ready(now(), pace_))) {
            std::deque<Output> outputs = std::exchange(outputs_, {});
            lock.unlock();
            show(std::move(outputs));
            lock.lock();
            continue;
        }
        if (frames_.empty() || (codec_ && inputs_.empty())) continue; // só a vez do painel mudou
        if (!codec_) {
            const Message first = frames_.front();
            // Uma referência própria: a interface pode soltar a dela enquanto o codec abre.
            ANativeWindow_acquire(window_.get());
            const WindowRef window(window_.get());
            const auto [video, fps, name] = std::tuple(video_, fps_, decoder_);
            lock.unlock();
            codec_ = open(first, window.get(), video, fps, name);
            if (!codec_) codec_ = open(first, window.get(), video, fps, {});
            lock.lock();
            if (!codec_) {
                log::error("tela", "nenhum decodificador H.264 aceitou {}x{}", video.width,
                           video.height);
                active_ = false;
                frames_.clear();
                lock.unlock();
                hide(Picture::Failed);
                lock.lock();
            }
            continue;
        }
        // Antes do Android 9, mudar os parâmetros com o decodificador aberto trava parte deles.
        if (polling_ && outgrown(frames_.front())) {
            closeCodec(lock);
            continue;
        }
        const Message frame = std::move(frames_.front());
        frames_.pop_front();
        const std::int32_t input = inputs_.front();
        inputs_.pop_front();
        lock.unlock();
        const bool accepted = feed(frame, input);
        lock.lock();
        if (!accepted) {
            frames_.clear();
            waitingKeyframe_ = true;
            ++resetsWanted_;
        }
    }
}

ScreenPlayer::CodecRef ScreenPlayer::open(const Message& first, ANativeWindow* window, Size video,
                                          std::int32_t fps, const std::string& name) {
    CodecRef codec(name.empty() ? AMediaCodec_createDecoderByType(kMime)
                                : AMediaCodec_createCodecByName(name.c_str()));
    if (!codec) return nullptr;

    const std::unique_ptr<AMediaFormat, FormatRelease> format(AMediaFormat_new());
    AMediaFormat_setString(format.get(), AMEDIAFORMAT_KEY_MIME, kMime);
    AMediaFormat_setInt32(format.get(), AMEDIAFORMAT_KEY_WIDTH, video.width);
    AMediaFormat_setInt32(format.get(), AMEDIAFORMAT_KEY_HEIGHT, video.height);
    AMediaFormat_setInt32(format.get(), AMEDIAFORMAT_KEY_FRAME_RATE, fps);
    if (__builtin_available(android 30, *)) {
        AMediaFormat_setInt32(format.get(), kLowLatency, 1);
    } else {
        AMediaFormat_setInt32(format.get(), kMediaTekLowLatency, 1);
    }
    AMediaFormat_setInt32(format.get(), kPriority, 0); // tempo real
    // O dobro do ritmo mantém o hardware em frequência alta e termina cada quadro mais cedo.
    AMediaFormat_setFloat(format.get(), kOperatingRate, static_cast<float>(fps * 2));
    // Um quadro de referência com texto denso pode passar do limite padrão de alguns aparelhos.
    AMediaFormat_setInt32(format.get(), AMEDIAFORMAT_KEY_MAX_INPUT_SIZE,
                          std::max(video.width * video.height, 1 << 20));
    // Nem todo codificador do PC grava o padrão de cor no vídeo, e o do Android seria outro.
    AMediaFormat_setInt32(format.get(), kColorStandard, kStandardBt709);
    AMediaFormat_setInt32(format.get(), kColorRange, kRangeLimited);
    AMediaFormat_setInt32(format.get(), kColorTransfer, kTransferSdr);
    parameters_ = parametersOf(first.payload);
    // Os parâmetros vêm no primeiro quadro; alguns decodificadores só os aceitam aqui.
    h264::forEachNal(first.payload, [&](BytesView nal) {
        const std::uint8_t type = h264::nalType(nal[0]);
        if (type != h264::kSps && type != h264::kPps) return;
        Bytes unit;
        h264::appendNal(unit, nal);
        AMediaFormat_setBuffer(format.get(),
                               type == h264::kSps ? kFirstParameters : kSecondParameters,
                               unit.data(), unit.size());
    });

    bool notifies = false;
    if (__builtin_available(android 28, *)) {
        const AMediaCodecOnAsyncNotifyCallback callbacks{&onInput, &onOutput, &onFormat, &onError};
        notifies = AMediaCodec_setAsyncNotifyCallback(codec.get(), callbacks, this) == AMEDIA_OK;
        if (!notifies) return nullptr;
    }
    reportsRender_ = false;
    if (__builtin_available(android 33, *)) {
        reportsRender_ =
            AMediaCodec_setOnFrameRenderedCallback(codec.get(), &onRendered, this) == AMEDIA_OK;
    }
    if (AMediaCodec_configure(codec.get(), format.get(), window, nullptr, 0) != AMEDIA_OK ||
        AMediaCodec_start(codec.get()) != AMEDIA_OK) {
        log::warn("tela", "decodificador {} recusou a configuração",
                  name.empty() ? "padrão" : name);
        return nullptr;
    }
    pace_ = Micros{0};
    if (!notifies) {
        pace_ = Micros{static_cast<Micros::rep>(1e6 * kPanelMargin / refreshRate_)};
        polling_ = true;
        poller_ = std::thread([this, opened = codec.get()] { poll(opened); });
    }
    log::info("tela", "decodificando {}x{} a {} fps", video.width, video.height, fps);
    return codec;
}

void ScreenPlayer::poll(AMediaCodec* codec) {
    while (polling_) {
        const ssize_t input = AMediaCodec_dequeueInputBuffer(codec, 0);
        if (input >= 0) onInput(codec, this, static_cast<std::int32_t>(input));
        AMediaCodecBufferInfo info{};
        const ssize_t output = AMediaCodec_dequeueOutputBuffer(codec, &info, kPollInterval.count());
        if (output >= 0) {
            onOutput(codec, this, static_cast<std::int32_t>(output), &info);
        } else if (output != AMEDIACODEC_INFO_TRY_AGAIN_LATER &&
                   output != AMEDIACODEC_INFO_OUTPUT_FORMAT_CHANGED &&
                   output != AMEDIACODEC_INFO_OUTPUT_BUFFERS_CHANGED) {
            return onError(codec, this, AMEDIA_ERROR_UNKNOWN, 0, nullptr);
        }
    }
}

// O decodificador espera seus próprios avisos ao fechar; a trava não pode estar presa.
void ScreenPlayer::closeCodec(std::unique_lock<std::mutex>& lock) {
    lock.unlock();
    polling_ = false;
    if (poller_.joinable()) poller_.join();
    codec_.reset();
    held_.reset();
    panel_ = {};
    lock.lock();
    inputs_.clear();
    outputs_.clear();
}

bool ScreenPlayer::outgrown(const Message& frame) const {
    if (!frame.keyframe) return false;
    const Bytes parameters = parametersOf(frame.payload);
    return !parameters.empty() && parameters != parameters_;
}

bool ScreenPlayer::feed(const Message& frame, std::int32_t input) {
    std::size_t capacity = 0;
    std::uint8_t* buffer =
        AMediaCodec_getInputBuffer(codec_.get(), static_cast<std::size_t>(input), &capacity);
    if (buffer == nullptr || capacity < frame.payload.size()) return false;
    std::memcpy(buffer, frame.payload.data(), frame.payload.size());
    // O instante da captura identifica o quadro na saída.
    return AMediaCodec_queueInputBuffer(codec_.get(), static_cast<std::size_t>(input), 0,
                                        frame.payload.size(), frame.captureUs, 0) == AMEDIA_OK;
}

void ScreenPlayer::show(std::deque<Output> outputs) {
    if (held_) outputs.push_front(*std::exchange(held_, std::nullopt));
    // Com mais de um quadro pronto, só o último interessa: os outros já estão atrasados.
    for (; outputs.size() > 1; outputs.pop_front()) {
        AMediaCodec_releaseOutputBuffer(codec_.get(),
                                        static_cast<std::size_t>(outputs.front().index), false);
    }
    const Output latest = outputs.front();
    const Micros current = now();
    if (!panel_.ready(current, pace_)) {
        held_ = latest;
        return;
    }
    panel_.take(current, pace_);
    // Com hora marcada, o Android troca um quadro que ainda não foi à tela pelo seguinte. Sem ela,
    // todos entram em fila, e um painel mais lento que o vídeo acumularia atraso.
    if (AMediaCodec_releaseOutputBufferAtTime(codec_.get(), static_cast<std::size_t>(latest.index),
                                              current.count() * 1'000) != AMEDIA_OK) {
        return;
    }
    if (!reportsRender_) {
        hooks_.presented(static_cast<std::uint64_t>(latest.captureUs), current);
    }
    reveal();
}

// ---- Avisos do MediaCodec, em thread do sistema ----

void ScreenPlayer::onInput(AMediaCodec* /*codec*/, void* self, std::int32_t index) {
    auto& player = *static_cast<ScreenPlayer*>(self);
    {
        const std::lock_guard lock(player.mutex_);
        player.inputs_.push_back(index);
    }
    player.changed_.notify_all();
}

void ScreenPlayer::onOutput(AMediaCodec* /*codec*/, void* self, std::int32_t index,
                            AMediaCodecBufferInfo* info) {
    auto& player = *static_cast<ScreenPlayer*>(self);
    {
        const std::lock_guard lock(player.mutex_);
        player.outputs_.push_back({index, info->presentationTimeUs});
    }
    player.changed_.notify_all();
}

void ScreenPlayer::onFormat(AMediaCodec* /*codec*/, void* /*self*/, AMediaFormat* /*format*/) {}

void ScreenPlayer::onError(AMediaCodec* /*codec*/, void* self, media_status_t error,
                           std::int32_t /*action*/, const char* /*detail*/) {
    log::warn("tela", "o decodificador falhou ({}); recomeçando", static_cast<int>(error));
    auto& player = *static_cast<ScreenPlayer*>(self);
    {
        const std::lock_guard lock(player.mutex_);
        // O preferido falhou em uso: a próxima tentativa fica com o padrão do sistema.
        player.decoder_.clear();
        player.frames_.clear();
        player.waitingKeyframe_ = true;
        ++player.resetsWanted_;
    }
    player.changed_.notify_all();
}

void ScreenPlayer::onRendered(AMediaCodec* /*codec*/, void* self, std::int64_t mediaUs,
                              std::int64_t systemNs) {
    // Alguns aparelhos informam zero ou um instante no futuro; o do próprio aviso é mais honesto.
    const Micros current = now();
    const Micros shown{systemNs / 1000};
    static_cast<ScreenPlayer*>(self)->hooks_.presented(
        static_cast<std::uint64_t>(mediaUs),
        shown > Micros{0} && shown <= current ? shown : current);
}

} // namespace md::android
