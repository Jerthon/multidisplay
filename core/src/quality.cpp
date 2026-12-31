#include "md/core/quality.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

#include "md/core/viewport.hpp"

namespace md {
namespace {

// Limiares definidos pelo PRD.
constexpr double kLossLimit = 0.01;
constexpr Micros kQueueLimit{33'000};
constexpr Micros kPressureTime{2'000'000};
constexpr Micros kRecoveryHold{15'000'000};

// Situação grave: corta mais fundo, sem esperar os dois segundos, para não acumular atraso.
constexpr double kSevereLoss = 0.10;
constexpr Micros kSevereQueue{100'000};
constexpr Micros kLongestHold{1'000'000};
// Tempo de um corte chegar ao outro lado e voltar em um relatório.
constexpr Micros kSettleTime{200'000};

// Quanto a taxa sobe por segundo, e quanto sobe perto de onde a fila já se formou há pouco.
constexpr double kGrowth = 0.15;
constexpr double kCautiousGrowth = 0.02;
constexpr Micros kCeilingMemory{10'000'000};
constexpr Micros kLongestStep{500'000};
// Falta de banda por este tempo é da rede, e não de um soluço do sinal. A taxa então vai para uma
// parte do que ela leva.
constexpr Micros kConfirmation{250'000};
constexpr double kSafeShare = 0.9;
// A fila que volta antes disto, depois de esvaziada, ainda é a mesma falta de banda.
constexpr Micros kRelapse{500'000};
// Mandando menos que esta parte do permitido, o pouco que chega não mede a rede.
constexpr double kBusy = 0.5;
// Um limite recém-medido é posto à prova assim que a fila some, dobrando a cada décimo de segundo.
// Se a rede encher de novo, a prova seguinte espera. Fracassadas todas, a rede é mesmo assim, e a
// taxa cai para o que cabe.
constexpr double kDoubling = 0.1;    // segundos
constexpr Micros kClearPath{10'000}; // com mais fila que isto a prova não avança
constexpr std::array<Micros, 2> kTrialWaits{{Micros{0}, Micros{500'000}}};
// Um quadro que não cabe na rede segura os seguintes, mas nem todo relatório flagra a espera.
constexpr Micros kCrowdedMemory{300'000};
// Chegar menos que esta parte do que saiu é sinal de rede cheia.
constexpr double kDelivered = 0.9;
// Parte da capacidade que se usa enquanto há fila, para ela se desfazer.
constexpr double kDrainShare = 0.8;
// Quantas vezes a taxa de referência a rede precisa levar para deixar de ser um limite.
constexpr double kAmple = 4.0;

// Um aperto mais curto que isto é um soluço da rede sem fio, e não o fim da estabilidade.
constexpr Micros kHiccup{700'000};
// Um degrau novo que se sustenta por este tempo está provado. O que fracassa antes disso faz a
// próxima subida esperar mais, para a imagem não oscilar.
constexpr Micros kProbeWindow{10'000'000};
constexpr Micros kCautiousHold{30'000'000};

constexpr double kEncoderOverload = 0.9;
constexpr double kLoadMemory = 2.0; // segundos
// Depois de uma subida que o processador não aguentou, só vale repetir quando ele estiver mais
// livre do que naquela hora. Passado este tempo, tenta-se de qualquer modo.
constexpr double kFreer = 0.85;
constexpr Micros kPatience{300'000'000};
// Mudanças menores que isto não compensam reconfigurar o codificador.
constexpr double kRateDeadband = 0.05;
// Abaixo da metade da taxa do degrau, a pessoa merece saber por que a imagem piorou. A média evita
// que um soluço da rede mostre um aviso que some antes de alguém conseguir ler.
constexpr double kReducedRate = 0.5;
constexpr double kRestoredRate = 0.6;
constexpr double kNoticeMemory = 1.0; // segundos

// Um vídeo de 24 quadros por segundo muda a cada 42 ms: antes disto, a imagem não parou.
constexpr Micros kStillAfter{50'000};
// Prazo do PRD para a imagem parada ficar nítida, contado do último quadro que pesou na taxa.
constexpr Micros kRefineTime{500'000};
// Alguns codificadores buscam detalhes que ninguém mais vê; o ritmo cheio não os espera.
constexpr Micros kLongestRefine{1'000'000};
constexpr Micros kKeepAlive{100'000};

// A captura repete a imagem a cada 16 ms. Faltar uma repetição inteira é atraso de quem lê.
constexpr Micros kLate{32'000};
// Com movimento, a imagem seguinte já traz tudo. Só uma tela quieta precisa do pedido.
constexpr Micros kQuiet{300'000};
// No meio de um engasgo, a resposta poderia se perder também, e por isso o pedido espera ele
// passar. Num computador sempre sobrecarregado ele não passa, e a espera acaba aqui.
constexpr Micros kLongestWait{2'000'000};
// Sem resposta depois disto, o ambiente não tem o que mostrar, como com o monitor desligado.
constexpr int kMaxRequests = 3;

constexpr std::int32_t kThermalSevere = 3;
constexpr std::int32_t kThermalCritical = 4;

// Janelas do medidor. Com menos pacotes, um único perdido já pareceria passar de 1%.
constexpr std::uint64_t kLossWindowUs = 1'000'000;
constexpr std::uint64_t kLossPackets = 200;
constexpr std::uint64_t kBurstPackets = 40;
constexpr std::uint64_t kRateWindowUs = 100'000;
constexpr std::uint64_t kStalledWindowUs = 200'000;

double ratio(std::uint64_t part, std::uint64_t whole, std::uint64_t enough) {
    return std::min(static_cast<double>(part) / static_cast<double>(std::max(whole, enough)), 1.0);
}

} // namespace

void StillImage::encoded(Micros now, std::size_t bytes, std::size_t share) {
    if (bytes > share / 2) refineUntil_ = now + kRefineTime;
}

bool StillImage::repeatDue(Micros now) const {
    const Micros still = now - changedAt_;
    const bool refining = now < refineUntil_ && still >= kStillAfter && still < kLongestRefine;
    return refining || now - sentAt_ >= kKeepAlive;
}

void MissedImage::delivered(Micros now, bool fresh) {
    const bool late = deliveredAt_ && now - *deliveredAt_ > kLate;
    deliveredAt_ = now;
    if (fresh) quietSince_ = now;
    if (late) calmSince_ = now;
    if (unanswered_ == 0) {
        doubt_ = doubt_ || late;
    } else if (fresh || (unanswered_ == kMaxRequests && now - quietSince_ > kQuiet)) {
        unanswered_ = 0; // o próprio pedido interrompe a captura: esse atraso não conta
    }
}

bool MissedImage::due(Micros now) const {
    const bool insist = unanswered_ > 0 && unanswered_ < kMaxRequests;
    const Micros quiet = now - quietSince_;
    const bool calm = now - calmSince_ > kQuiet;
    return (doubt_ || insist) && quiet > kQuiet && (calm || quiet > kLongestWait);
}

void MissedImage::asked(Micros now) {
    doubt_ = false;
    ++unanswered_;
    quietSince_ = now;
}

std::optional<LinkSample> LinkMeter::add(const msg::ReceiverReport& report, std::uint64_t sentBytes,
                                         const SendStats& sent) {
    LinkSample sample;
    sample.queueDelay = Micros{report.queueDelayUs};
    sample.sendWait = sent.longestWait;
    if (!history_.empty()) {
        const msg::ReceiverReport& last = history_.back().report;
        // Totais só crescem. Um relatório que os desmente está atrasado ou foi forjado.
        if (report.at <= last.at || report.expected < last.expected || report.lost < last.lost ||
            report.bytes < last.bytes) {
            return std::nullopt;
        }
        // O que se perdeu antes de um silêncio só aparece depois dele, e nada diz sobre agora.
        if (!history_.back().silent) {
            sample.burstLoss =
                ratio(report.lost - last.lost, report.expected - last.expected, kBurstPackets);
        }
        sample.silent = report.bytes == last.bytes;
        // O mais recente que já dá uma janela completa; na falta dele, o mais antigo.
        const auto window = [&](auto complete) {
            const auto found = std::find_if(history_.rbegin(), history_.rend(), complete);
            return found == history_.rend() ? history_.front() : *found;
        };
        const Entry loss = window([&](const Entry& entry) {
            return report.at - entry.report.at >= kLossWindowUs &&
                   report.expected - entry.report.expected >= kLossPackets;
        });
        sample.lossRatio = ratio(report.lost - loss.report.lost,
                                 report.expected - loss.report.expected, kLossPackets);
        // Envio e chegada no mesmo período: comparar com outro faria uma rajada que já terminou
        // parecer falta de banda.
        const Entry rate = window(
            [&](const Entry& entry) { return report.at - entry.report.at >= kRateWindowUs; });
        const double perSecond = 8e6 / static_cast<double>(report.at - rate.report.at);
        sample.receivedBps = static_cast<double>(report.bytes - rate.report.bytes) * perSecond;
        sample.sentBps = static_cast<double>(sentBytes - rate.sent) * perSecond;
        sample.stalled = report.at - rate.report.at > kStalledWindowUs;
        while (history_.front().report.at < loss.report.at) history_.pop_front();
    }
    history_.push_back({report, sentBytes, sample.silent});
    const auto pending = static_cast<std::int64_t>(sent.packets - report.expected);
    offset_.add(Micros{static_cast<Micros::rep>(report.at)}, pending);
    const auto packetBytes = static_cast<double>(report.bytes) /
                             static_cast<double>(std::max<std::uint64_t>(report.expected, 1));
    sample.inFlight = static_cast<double>(pending - offset_.value()) * packetBytes;
    return sample;
}

namespace {

std::vector<VideoLevel> ladderOf(QualityProfile profile) {
    // Com 15 s por degrau, a volta à referência cabe em 60 s mesmo que a primeira tentativa
    // fracasse. As faixas de taxa se sobrepõem para que subir um degrau não o deixe sem banda.
    switch (profile) {
    case QualityProfile::Reading:
        return {{1.0, 60, 1.00, 0.35}, {1.0, 30, 0.50, 0.20}, {1.0, 30, 0.25, 0.06}};
    case QualityProfile::Fluidity:
        return {{1.0, 60, 1.00, 0.46},
                {0.75, 60, 0.56, 0.30},
                {0.5, 60, 0.36, 0.18},
                {0.5, 30, 0.22, 0.06}};
    case QualityProfile::Automatic: break;
    }
    // O último é o perfil de contingência do PRD: 720p a 30 fps com 4 Mb/s, partindo de Full HD.
    return {{1.0, 60, 1.00, 0.32},
            {0.75, 60, 0.50, 0.22},
            {0.75, 30, 0.32, 0.15},
            {2.0 / 3.0, 30, 0.20, 0.06}};
}

} // namespace

std::vector<VideoLevel> screenLevels(QualityProfile profile, std::int32_t panelHz) {
    std::vector<VideoLevel> levels = ladderOf(profile);
    for (VideoLevel& level : levels) level.fps = std::min(level.fps, std::max(panelHz, 30));
    return levels;
}

std::vector<VideoLevel> cameraLevels(std::int32_t maxHeight) {
    std::vector<VideoLevel> levels;
    const double reference = maxHeight;
    for (const std::int32_t height : {1080, 720, 540, 480}) {
        if (height > maxHeight) continue;
        const double scale = height / reference;
        const double rate = std::pow(scale, 1.5);
        levels.push_back({scale, 30, rate, rate * 0.5});
    }
    if (levels.empty()) levels.push_back({1.0, 30, 1.0, 0.5});
    return levels;
}

std::uint32_t referenceBitrate(Size video, std::int32_t fps, RouteKind route) {
    constexpr double kFullHd60 = 1920.0 * 1080.0 * 60.0;
    const double base = route == RouteKind::Usb ? 32e6 : 20e6;
    const double load = static_cast<double>(video.width) * video.height * fps / kFullHd60;
    // Imagens maiores comprimem melhor por pixel, daí o expoente menor que um.
    return static_cast<std::uint32_t>(std::clamp(base * std::pow(load, 0.75), 1e6, 60e6));
}

VideoQualityController::VideoQualityController(Size display, std::uint32_t referenceBps,
                                               std::vector<VideoLevel> levels)
    : display_(display), referenceBps_(referenceBps), levels_(std::move(levels)),
      rate_(referenceBps), recoveryHold_(kRecoveryHold) {
    if (levels_.empty()) levels_.push_back({});
    publish();
}

void VideoQualityController::reconfigure(Size display, std::uint32_t referenceBps,
                                         std::vector<VideoLevel> levels) {
    // Mantém a fração da taxa já aprendida: o enlace é o mesmo, só a imagem mudou.
    const double learned = std::clamp(rate_ / referenceBps_, 0.0, 1.0);
    display_ = display;
    referenceBps_ = referenceBps;
    levels_ = std::move(levels);
    if (levels_.empty()) levels_.push_back({});
    level_ = std::clamp(level_, thermalFloor(), lastLevel());
    rate_ = referenceBps_ * std::min(learned, level().maxRate);
    pressuredSince_.reset();
    stableSince_.reset();
    refusedLoad_.reset();
    publish();
}

LinkLimit VideoQualityController::limit() const {
    return {static_cast<std::uint32_t>(capacity_ * (queued_ ? kDrainShare : 1.0)), drainedAt_};
}

void VideoQualityController::measureCapacity(Micros now, double elapsed, bool saturated,
                                             const LinkSample& sample) {
    if (queued_) queuedAt_ = now;
    if (now - queuedAt_ > kRelapse) chokedSince_.reset();
    if (saturated) {
        if (!chokedSince_) chokedSince_ = now;
        // Um dos lados ou o sinal pode ter só parado por um instante. Sem quase nada saindo ou
        // chegando, a medida só vale se isso durar.
        const double allowed =
            capacity_ > 0.0 ? std::min(capacity_, usableRate(now)) : usableRate(now);
        const bool weak =
            sample.stalled || sample.receivedBps < floorRate() || sample.sentBps < allowed * kBusy;
        if (weak && now - *chokedSince_ < kConfirmation) return;
        if (capacity_ == 0.0) {
            const bool relapse = now - saturatedAt_ < kCeilingMemory;
            failedTrials_ = relapse ? std::min(failedTrials_ + 1, kTrialWaits.size()) : 0;
        }
        // Vale sempre a medida mais nova: a primeira ainda mistura a rede de antes da queda.
        capacity_ = std::max(sample.receivedBps, floorRate());
        saturatedAt_ = now;
        if (std::exchange(onTrial_, false) && ++failedTrials_ == kTrialWaits.size()) {
            rate_ = std::min(rate_, capacity_ * kSafeShare);
        }
    } else if (capacity_ > 0.0) {
        const Micros since = now - saturatedAt_;
        if (!queued_ && inDoubt() && since >= kTrialWaits[failedTrials_]) {
            onTrial_ = true;
            if (sample.queueDelay < kClearPath) {
                capacity_ *= std::exp2(std::min(elapsed / kDoubling, 1.0));
            }
        } else {
            capacity_ *= 1.0 + elapsed * (since < kCeilingMemory ? kCautiousGrowth : kGrowth);
        }
        // O que acabou de chegar prova que cabe. Depois de um soluço da rede sem fio, em que tudo
        // chega de uma vez, isso já devolve o que ele tirou.
        capacity_ = std::max(capacity_, sample.receivedBps);
        if (capacity_ > referenceBps_ * kAmple) {
            capacity_ = 0.0;
            onTrial_ = false;
        }
    }
}

bool VideoQualityController::inDoubt() const {
    return capacity_ > 0.0 && failedTrials_ < kTrialWaits.size();
}

double VideoQualityController::floorRate() const {
    return referenceBps_ * levels_.back().minRate;
}

double VideoQualityController::usableRate(Micros now) const {
    const bool lasting = chokedSince_ && now - *chokedSince_ >= kConfirmation;
    if (!inDoubt() || (failedTrials_ == 0 && !lasting)) return rate_;
    return std::min(rate_, std::max(capacity_ * kSafeShare, floorRate()));
}

void VideoQualityController::holdUntilDrained(Micros now, bool begin, const LinkSample& sample) {
    const bool holding = now < drainedAt_;
    if (!holding && (!begin || now < drainedAt_ + kSettleTime)) return;
    if (holding && sample.silent) {
        drainedAt_ = now; // nada mais chega: a fila acabou, e o que falta se perdeu no caminho
        return;
    }
    if (!holding) holdLimit_ = now + kLongestHold;
    // Refeita a cada relatório: a fila que o par vê é a de quando o último pacote entrou nela, mas
    // a conta do que ainda não chegou é sempre a de agora.
    const double pace = capacity_ > 0.0 ? capacity_ : std::max(sample.receivedBps, floorRate());
    const double left = sample.inFlight * 8e6 / pace;
    const double most = static_cast<double>((holdLimit_ - now).count());
    drainedAt_ = now + Micros{static_cast<Micros::rep>(std::min(left, most))};
}

void VideoQualityController::adjustRate(Micros now, double elapsed, const LinkSample& sample) {
    const bool severe = sample.queueDelay > kSevereQueue || sample.burstLoss > kSevereLoss;
    queued_ = severe || sample.queueDelay > kQueueLimit;
    // Quando chega bem menos do que saiu, o que chega é a capacidade do enlace. Quando chega tudo,
    // a fila é de outro tráfego na mesma rede ou já está se desfazendo.
    const bool saturated = queued_ && sample.receivedBps < sample.sentBps * kDelivered;
    // O limite de envio e a pausa agem na hora e se desfazem na hora. A taxa demora a voltar, então
    // só cai quando fica claro que não era um soluço.
    measureCapacity(now, elapsed, saturated, sample);
    holdUntilDrained(now, severe && saturated, sample);

    const bool limited = capacity_ > 0.0 && capacity_ < rate_;
    if (!limited) limitedSince_.reset();
    if (limited && !limitedSince_) limitedSince_ = now;
    if (limited && !inDoubt()) {
        if (now - *limitedSince_ >= kConfirmation) rate_ = capacity_ * kSafeShare;
    } else if (queued_) {
        // Chegando mais do que sai, a fila já se desfaz sozinha. Não chegando nada, a que o par
        // relata é a de antes.
        const bool standing = !saturated && !sample.silent && !sample.stalled &&
                              sample.receivedBps * kDelivered <= sample.sentBps;
        if (standing && now >= settledAt_) {
            // O teto vale para um relatório absurdo, que não pode desligar o controle.
            settledAt_ = now + std::min(sample.queueDelay, kLongestHold) + kSettleTime;
            const double cut = severe ? 0.75 : 0.9;
            capacity_ *= cut;
            // Um codificador que já passa da taxa pedida não mandaria menos com uma menor, e ela
            // faria falta quando o conteúdo mudasse. Quem o segura é o limite de envio.
            if (!limited && !crowded(now)) {
                // Se o conteúdo usa bem menos que a taxa, cortar só a folga não mudaria nada.
                const bool idle = sample.sentBps < rate_ * kBusy;
                if (idle && sample.sentBps > floorRate()) rate_ = sample.sentBps;
                rate_ *= cut;
            }
        }
    } else if (sample.lossRatio <= kLossLimit && !crowded(now)) {
        const bool near = capacity_ > 0.0 && now - saturatedAt_ < kCeilingMemory &&
                          rate_ > capacity_ * kSafeShare;
        rate_ *= 1.0 + elapsed * (near ? kCautiousGrowth : kGrowth);
    }
    // Perda sem fila não pede corte, só que a taxa pare de subir: quem reduz são os degraus. O
    // mesmo vale para a fila daqui, que só se forma quando o codificador passa da taxa pedida.
    rate_ = std::clamp(rate_, floorRate(), referenceBps_ * level().maxRate);
}

bool VideoQualityController::crowded(Micros now) const {
    return crowdedAt_ && now - *crowdedAt_ < kCrowdedMemory;
}

bool VideoQualityController::update(Micros now, const LinkSample& sample) {
    const double elapsed =
        static_cast<double>(std::min(now - updatedAt_, kLongestStep).count()) / 1e6;
    updatedAt_ = now;
    load_ += (sample.encodeLoad - load_) * elapsed / kLoadMemory;
    if (sample.sendWait > kQueueLimit) crowdedAt_ = now;
    adjustRate(now, elapsed, sample);

    const bool congested =
        sample.lossRatio > kLossLimit || sample.queueDelay > kQueueLimit || crowded(now);
    const bool overloaded = sample.encodeLoad > kEncoderOverload;
    // Taxa abaixo do mínimo do degrau: a imagem ficaria borrada, melhor reduzir pixels ou fps.
    const double usable = usableRate(now);
    const bool starved = usable < referenceBps_ * level().minRate;
    const double share = usable / (referenceBps_ * level().maxRate);
    steadyShare_ += (share - steadyShare_) * elapsed / kNoticeMemory;

    if (steppedUpAt_ && now - *steppedUpAt_ >= kProbeWindow) {
        steppedUpAt_.reset();
        recoveryHold_ = kRecoveryHold;
    }
    if (!stableSince_) stableSince_ = now;
    if (congested || starved || overloaded) {
        if (!pressuredSince_) pressuredSince_ = now;
        if (now - *pressuredSince_ >= kHiccup) stableSince_ = now;
        if (now - *pressuredSince_ >= kPressureTime) {
            stepDown(now, overloaded ? Reason::Performance : Reason::Congestion);
        }
    } else {
        pressuredSince_.reset();
        if (now - *stableSince_ >= recoveryHold_) stepUp(now);
    }
    return publish();
}

// Cair logo depois de subir mostra que o degrau de cima não cabe: a próxima tentativa demora mais.
void VideoQualityController::stepDown(Micros now, Reason cause) {
    pressuredSince_ = now;
    if (level_ >= lastLevel()) return;
    refusedLoad_.reset();
    if (steppedUpAt_) {
        recoveryHold_ = kCautiousHold;
        if (cause == Reason::Performance) refusedLoad_ = triedLoad_;
    }
    steppedUpAt_.reset();
    ++level_;
    cause_ = cause;
    rate_ = std::min(rate_, referenceBps_ * level().maxRate);
}

void VideoQualityController::stepUp(Micros now) {
    if (level_ <= thermalFloor()) {
        stableSince_ = now; // calor não é estabilidade: a contagem começa quando ele passar
        return;
    }
    // A taxa já mostrou o que a rede aguenta. Sem o mínimo do degrau acima, subir só faria a imagem
    // oscilar.
    const VideoLevel& above = levels_[static_cast<std::size_t>(level_ - 1)];
    if (usableRate(now) < referenceBps_ * above.minRate) return;
    if (refusedLoad_ && load_ > *refusedLoad_ * kFreer && now - *stableSince_ < kPatience) return;
    --level_;
    refusedLoad_.reset(); // valia para o degrau que ficou para trás
    triedLoad_ = load_;
    stableSince_ = now;
    steppedUpAt_ = now;
    if (level_ == 0) cause_ = Reason::None;
}

std::int32_t VideoQualityController::thermalFloor() const {
    if (thermal_ >= kThermalCritical) return lastLevel();
    return thermal_ >= kThermalSevere ? (lastLevel() + 1) / 2 : 0;
}

bool VideoQualityController::setThermal(Micros now, std::int32_t status) {
    thermal_ = status;
    if (level_ < thermalFloor()) {
        level_ = thermalFloor();
        cause_ = Reason::Thermal;
        refusedLoad_.reset();
        rate_ = std::min(rate_, referenceBps_ * level().maxRate);
        stableSince_ = now;
    }
    return publish();
}

bool VideoQualityController::publish() {
    VideoTarget next;
    next.level = level_;
    next.video = scaledVideoSize(display_, level().scale);
    next.fps = level().fps;
    next.bitrate = static_cast<std::uint32_t>(usableRate(updatedAt_));
    if (steadyShare_ < kReducedRate) reduced_ = true;
    if (steadyShare_ > kRestoredRate) reduced_ = false;
    const Reason thin = reduced_ ? Reason::Congestion : Reason::None;
    next.cause = level_ > 0 ? cause_ : thin;

    const double previous = target_.bitrate;
    const bool sameShape = next.level == target_.level && next.video == target_.video &&
                           next.fps == target_.fps && next.cause == target_.cause;
    if (sameShape && std::abs(next.bitrate - previous) < previous * kRateDeadband) return false;
    target_ = next;
    return true;
}

} // namespace md
