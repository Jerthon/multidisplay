#include "screen_encoder.hpp"

#include <algorithm>
#include <array>
#include <utility>

#include "md/core/log.hpp"
#include "md/windows/com.hpp"

namespace md::win {
namespace {

// De quanto em quanto tempo uma imagem parada pode ser repetida. `StillImage` escolhe quais seguem.
constexpr Micros kRepeat{16'000};
constexpr Micros kCongestedRetry{4'000};
constexpr DWORD kReopenMs = 100;
// O monitor some por um instante quando muda de tamanho.
constexpr Micros kGoneLimit{2'000'000};
constexpr Micros kRefusedLimit{5'000'000};
// A primeira imagem vem na hora. Sem ela, a cópia não começou de verdade, e vale refazê-la.
constexpr Micros kFirstImageLimit{2'000'000};
// Uma mudança pequena de taxa não compensa: há placa que gasta um quadro de referência em cada uma.
constexpr std::uint32_t kRateSteps = 10;

// Uma cor só, que o conversor estica até o tamanho do vídeo.
std::array<std::uint8_t, 16> blackPixels{};
const pixels::Bgra kBlack{blackPixels.data(), 8, {2, 2}};

Micros::rep intervalOf(std::int32_t fps) {
    return 1'000'000 / std::max(fps, 1);
}

} // namespace

ScreenEncoder::ScreenEncoder(Display display, VideoCodec codec,
                             const H264Encoder::Settings& settings, Events events)
    : display_(std::move(display)), codec_(std::move(codec)), events_(std::move(events)),
      interval_(intervalOf(settings.fps)), bitrate_(settings.bitrate), wanted_(settings),
      thread_([this] { run(); }) {}

ScreenEncoder::~ScreenEncoder() {
    ::SetEvent(stop_.get());
    thread_.join();
}

void ScreenEncoder::setBitrate(std::uint32_t bps) {
    bitrate_ = bps;
    const std::lock_guard lock(mutex_);
    wanted_.bitrate = bps;
}

void ScreenEncoder::setVideo(Size video, std::int32_t fps) {
    interval_ = intervalOf(fps);
    const std::lock_guard lock(mutex_);
    wanted_.video = video;
    wanted_.fps = fps;
    still_.hurry();
}

void ScreenEncoder::forceKeyframe() {
    const std::lock_guard lock(mutex_);
    keyframe_ = true;
    still_.hurry();
}

void ScreenEncoder::run() {
    const PreciseWaits waits;
    Reason failure = Reason::None;
    // Só a falta da captura faz esta espera durar: com ela, quem marca o ritmo é a própria tela.
    while (failure == Reason::None &&
           ::WaitForSingleObject(stop_.get(), duplication_ || !troubledAt_ ? 0 : kReopenMs) !=
               WAIT_OBJECT_0) {
        const Micros now = SteadyClock::instance().now();
        if (duplication_) {
            watch(now);
        } else {
            failure = open(now);
        }
        const Micros ready = SteadyClock::instance().now();
        if (picture_ != Picture::None && admit(ready) && !encode(ready)) {
            log::error("vídeo", "o codificador parou de responder");
            failure = Reason::Internal;
        }
    }
    encoder_.reset();
    duplication_.reset();
    if (failure != Reason::None) events_.failed(failure);
}

std::unique_ptr<Duplication> ScreenEncoder::duplicate(Duplication::Failure& failure) const {
    auto found = Duplication::open(display_.device, failure);
    if (found || !mirrored() || failure == Duplication::Failure::Protected) return found;
    return Duplication::open(display_.twin, failure);
}

Reason ScreenEncoder::open(Micros now) {
    Duplication::Failure failure{};
    duplication_ = duplicate(failure);
    // Atrás de uma tela de senha, o que o Windows diz das telas não serve para concluir nada.
    if (duplication_ || failure != Duplication::Failure::Protected) {
        const std::optional<Display> found = events_.locate();
        if (found && (found->device != display_.device || found->twin != display_.twin)) {
            duplication_.reset();
            return Reason::Replaced;
        }
        // Desligada, ela já não repete nada, e a outra tela não pode ir ao aparelho no lugar dela.
        if (!found && mirrored()) {
            duplication_.reset();
            failure = Duplication::Failure::Gone;
        }
    }
    if (duplication_) {
        openedAt_ = now;
        troubledAt_.reset();
        return Reason::None;
    }
    if (failure == Duplication::Failure::Protected) {
        if (std::exchange(picture_, Picture::Black) != Picture::Black) fresh_ = true;
        troubledAt_ = now;
        return Reason::None;
    }
    const Micros since = now - troubledAt_.value_or(now);
    if (!troubledAt_) troubledAt_ = now;
    if (failure == Duplication::Failure::Gone && since > kGoneLimit) return Reason::Revoked;
    if (since <= kRefusedLimit) return Reason::None;
    log::error("vídeo", "a placa de vídeo não oferece a cópia da tela");
    return Reason::Internal;
}

void ScreenEncoder::watch(Micros now) {
    Micros patience = kRepeat;
    if (fresh_) {
        const Micros opens = limiter_.opens(interval()) - now;
        patience = opens > Micros{0} ? opens : kCongestedRetry;
    }
    const auto update = duplication_->wait(std::chrono::ceil<Millis>(patience));
    if (update == Duplication::Update::Image) {
        picture_ = Picture::Screen;
        fresh_ = true;
    }
    const bool silent = picture_ != Picture::Screen && now - openedAt_ > kFirstImageLimit;
    if (update != Duplication::Update::Lost && !silent) return;
    duplication_.reset();
    if (picture_ == Picture::Screen) picture_ = Picture::None;
}

// Imagem nova, ou parada que ainda ganha nitidez, e só se houver vaga: pular aqui custa menos do que
// codificar um quadro que ficaria na fila.
bool ScreenEncoder::admit(Micros now) {
    const std::lock_guard lock(mutex_);
    if (!fresh_ && !still_.repeatDue(now)) return false;
    if (!limiter_.ready(now, interval()) || events_.congested()) return false;
    limiter_.take(now, interval());
    if (fresh_) {
        still_.changed(now);
    } else {
        still_.repeated(now);
    }
    return true;
}

bool ScreenEncoder::encode(Micros now) {
    H264Encoder::Settings wanted;
    bool keyframe = false;
    {
        const std::lock_guard lock(mutex_);
        wanted = wanted_;
        keyframe = std::exchange(keyframe_, false);
    }
    if (!prepare(wanted)) return false;
    bool readable = true;
    const auto result = encoder_->encode(
        [&](const pixels::Nv12& target) {
            if (picture_ == Picture::Black) {
                converter_.convert(kBlack, target);
            } else {
                readable = duplication_->read([&](const pixels::Bgra& image) {
                    // A tela repetida tem as proporções da outra, e não as do aparelho.
                    if (mirrored()) return converter_.convertInside(image, target);
                    converter_.convert(image, target);
                });
            }
        },
        now, keyframe);
    if (!readable) {
        duplication_.reset();
        picture_ = Picture::None;
    }
    fresh_ = result == H264Encoder::Result::Busy;
    if (fresh_ && keyframe) forceKeyframe();
    return result != H264Encoder::Result::Failed;
}

bool ScreenEncoder::prepare(const H264Encoder::Settings& wanted) {
    if (encoder_ && wanted.video == current_.video && wanted.fps == current_.fps) {
        const std::uint32_t difference =
            std::max(wanted.bitrate, current_.bitrate) - std::min(wanted.bitrate, current_.bitrate);
        if (difference <= current_.bitrate / kRateSteps) return true;
        if (encoder_->setBitrate(wanted.bitrate)) {
            current_.bitrate = wanted.bitrate;
            return true;
        }
    }
    // O antigo sai antes: há placa que só admite um punhado de codificadores ao mesmo tempo.
    encoder_.reset();
    encoder_ =
        H264Encoder::open(codec_, wanted, [this](Bytes&& data, Micros captured, bool keyframe) {
            encoded(std::move(data), captured, keyframe);
        });
    current_ = wanted;
    return encoder_ != nullptr;
}

void ScreenEncoder::encoded(Bytes&& data, Micros captured, bool keyframe) {
    const Micros now = SteadyClock::instance().now();
    const auto spent = static_cast<double>((now - captured).count());
    load_ = load_ * 0.9 + 0.1 * spent / static_cast<double>(interval_.load());
    const std::size_t share = bitrate_ / 8 * static_cast<std::uint64_t>(interval_) / 1'000'000;
    {
        const std::lock_guard lock(mutex_);
        still_.encoded(now, data.size(), share);
    }
    events_.frame(std::move(data), captured, keyframe);
}

} // namespace md::win
