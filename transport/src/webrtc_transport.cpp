// Cola entre a biblioteca WebRTC e a sessão: abertura, conferência do caminho e ritmo de envio.
#include "md/transport/webrtc_transport.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <utility>

#include <rtc/rtc.hpp>

#include "md/core/log.hpp"
#include "md/media/rtp.hpp"
#include "md/transport/event_gate.hpp"
#include "md/transport/video_pacer.hpp"

namespace md {
namespace {

// Um fluxo de mídia como descrito no SDP. Os dois lados usam a mesma tabela.
struct TrackSpec {
    StreamId stream;
    const char* mid;
    std::uint8_t payloadType;
    std::uint32_t clockRate;
    const char* profile;
};
constexpr std::array<TrackSpec, 4> kTracks{{
    {StreamId::Screen, "screen", 96, 90'000,
     "profile-level-id=42e033;packetization-mode=1;level-asymmetry-allowed=1"},
    {StreamId::Playback, "playback", 111, 48'000, "minptime=10;stereo=1;sprop-stereo=1"},
    {StreamId::Microphone, "microphone", 112, 48'000, "minptime=10;useinbandfec=1"},
    {StreamId::Camera, "camera", 97, 90'000,
     "profile-level-id=42e01f;packetization-mode=1;level-asymmetry-allowed=1"},
}};

constexpr std::size_t kMaxControl = std::size_t{64} * 1024;
// Fila de comandos parada neste tamanho significa que o par deixou de responder.
constexpr std::size_t kControlStuck = std::size_t{512} * 1024;
// Movimentos de toque em espera além disto já estão velhos.
constexpr std::size_t kTouchPressure = 2048;
constexpr Micros kMaintenance{5'000};
constexpr std::size_t kMaxEarly = 64;
// Cobre uma retransmissão do SCTP sem atrasar de forma perceptível o encerramento.
constexpr Millis kFarewell{300};
// A biblioteca SCTP às vezes conta um uso a mais de uma associação abortada e nunca a solta. Tudo o
// que usa o OpenSSL já terminou bem antes disso.
constexpr Millis kFinishLimit{2'000};

// Os prazos de fábrica servem à internet: um comando ou toque perdido só voltaria em 200 ms, e
// depois de uma queda curta a espera entre tentativas passaria de 3 s. As tentativas cobrem com
// folga os 5 s em que a sessão ainda pode voltar.
void useLocalNetworkTimings() {
    static const bool once = [] {
        rtc::SctpSettings settings;
        settings.minRetransmitTimeout = Millis{60};
        settings.initialRetransmitTimeout = Millis{250};
        settings.maxRetransmitTimeout = Millis{1'000};
        settings.maxRetransmitAttempts = 12;
        rtc::SetSctpSettings(settings);
        return true;
    }();
    (void)once;
}

const TrackSpec& specOf(StreamId stream) {
    return *std::ranges::find(kTracks, stream, &TrackSpec::stream);
}

// Único por fluxo. Basta ser distinto dentro da sessão, pois cada uma tem chaves próprias.
std::uint32_t ssrcOf(StreamId stream) {
    return 0x4D440000U + static_cast<std::uint32_t>(stream);
}

rtc::Description::Media describe(const TrackSpec& spec, bool sending) {
    const auto direction =
        sending ? rtc::Description::Direction::SendOnly : rtc::Description::Direction::RecvOnly;
    const bool video = spec.clockRate == 90'000;
    rtc::Description::Media media =
        video ? rtc::Description::Media(rtc::Description::Video(spec.mid, direction))
              : rtc::Description::Media(rtc::Description::Audio(spec.mid, direction));
    rtc::Description::Media::RtpMap map(spec.payloadType);
    map.format = video ? "H264" : "opus";
    map.clockRate = static_cast<int>(spec.clockRate);
    if (!video) map.encParams = "2"; // a RFC 7587 fixa dois canais mesmo para voz
    map.fmtps.emplace_back(spec.profile);
    if (video) {
        map.addFeedback("nack");
        map.addFeedback("nack pli");
    }
    media.addRtpMap(map);
    media.addExtMap(rtc::Description::Entry::ExtMap(rtp::kFrameInfoExtension, rtp::kFrameInfoUri));
    if (sending) media.addSSRC(ssrcOf(spec.stream), "multidisplay");
    return media;
}

rtc::binary toBinary(BytesView data) {
    const auto* begin = reinterpret_cast<const std::byte*>(data.data());
    return {begin, begin + data.size()};
}

BytesView toBytes(const rtc::binary& data) {
    return {reinterpret_cast<const std::uint8_t*>(data.data()), data.size()};
}

// Recebe tudo o que foi decifrado, antes da distribuição por trilha da biblioteca.
class Intake final : public rtc::MediaHandler {
  public:
    explicit Intake(std::function<void(BytesView)> sink) : sink_(std::move(sink)) {}
    void incoming(rtc::message_vector& messages, const rtc::message_callback& /*send*/) override {
        for (const auto& message : messages) {
            if (message) sink_(toBytes(*message));
        }
        messages.clear();
    }

  private:
    std::function<void(BytesView)> sink_;
};

} // namespace

class WebRtcTransport::Impl {
  public:
    Impl(std::unique_ptr<LinkConnection> signaling, LanRoute route)
        : route_(std::move(route)), signaling_(std::move(signaling)),
          videoOut_(route_.role == Role::Host ? StreamId::Screen : StreamId::Camera),
          audioOut_(route_.role == Role::Host ? StreamId::Playback : StreamId::Microphone),
          videoIn_(route_.role == Role::Host ? StreamId::Camera : StreamId::Screen),
          audioIn_(route_.role == Role::Host ? StreamId::Microphone : StreamId::Playback),
          pacer_(rtp::Packetizer(specOf(videoOut_).payloadType, ssrcOf(videoOut_), 90'000)),
          audioPacketizer_(specOf(audioOut_).payloadType, ssrcOf(audioOut_), 48'000),
          receiver_(videoIn_,
                    {.frame =
                         [this](Message&& frame) {
                             gate_.deliver([&](TransportListener& listener) {
                                 listener.onMedia(std::move(frame));
                             });
                         },
                     .nack =
                         [this](std::span<const std::uint16_t> wanted) {
                             sendPacket(videoIn_,
                                        rtp::buildNack(feedbackSsrc(), ssrcOf(videoIn_), wanted));
                         },
                     .requestKeyframe =
                         [this] {
                             sendPacket(videoIn_, rtp::buildPli(feedbackSsrc(), ssrcOf(videoIn_)));
                         }}) {}

    void start(TransportListener& listener);
    void close();

    bool sendControl(BytesView data);
    bool sendFeedback(BytesView data);
    bool sendTouch(BytesView data, bool droppable);
    bool sendMedia(Message&& message);

    [[nodiscard]] LanRoute const& route() const { return route_; }
    [[nodiscard]] StreamId videoOut() const { return videoOut_; }

    void discard(StreamId stream) {
        if (stream != videoOut_) return;
        const std::lock_guard lock(sendMutex_);
        pacer_.discard();
    }
    void setTargetBitrate(StreamId stream, std::uint32_t bps) {
        if (stream != videoOut_) return;
        const std::lock_guard lock(sendMutex_);
        pacer_.setTargetBitrate(bps);
    }
    void setLinkLimit(StreamId stream, LinkLimit limit) {
        if (stream != videoOut_) return;
        const std::lock_guard lock(sendMutex_);
        pacer_.setLinkLimit(limit);
    }
    Micros backlog(StreamId stream) const {
        if (stream != videoOut_) return Micros{0};
        const std::lock_guard lock(sendMutex_);
        return pacer_.backlog(now());
    }
    SendStats takeSendStats(StreamId stream) {
        if (stream != videoOut_) return {};
        const std::lock_guard lock(sendMutex_);
        return pacer_.takeStats(now());
    }
    ReceiveCounters received(StreamId stream) const {
        const std::lock_guard lock(receiveMutex_);
        if (stream == videoIn_) return receiver_.counters(now());
        return stream == audioIn_ ? audioCounters_ : ReceiveCounters{};
    }

  private:
    static Micros now() { return SteadyClock::instance().now(); }
    [[nodiscard]] std::uint32_t feedbackSsrc() const {
        return 0x4D44FF00U + static_cast<std::uint32_t>(route_.role);
    }

    void createConnection();
    void openChannels();
    void signalingLoop();
    void handle(const msg::RtcDescription& description);
    void addCandidate(rtc::Candidate candidate);
    void senderLoop();
    void onPacket(BytesView packet);
    void onAudio(const rtp::Packet& packet);
    void onStateChange(rtc::PeerConnection::State state);
    void checkReady();
    void onControl(BytesView data);
    [[nodiscard]] bool pathAllowed();
    void sendPacket(StreamId stream, const Bytes& packet);
    void fail(Reason reason);

    const LanRoute route_;
    std::unique_ptr<LinkConnection> signaling_;
    const StreamId videoOut_;
    const StreamId audioOut_;
    const StreamId videoIn_;
    const StreamId audioIn_;
    EventGate gate_;
    // Por onde a biblioteca entra. Ela pode chamar de volta depois do fim, e por isso guarda só a
    // porta: com o transporte na mão, acabaria por destruí-lo dentro dela mesma.
    const std::shared_ptr<Gate<Impl>> library_ = std::make_shared<Gate<Impl>>();

    std::shared_ptr<rtc::PeerConnection> connection_;
    std::array<std::shared_ptr<rtc::Track>, kStreamCount> tracks_;
    std::shared_ptr<rtc::DataChannel> control_;
    std::shared_ptr<rtc::DataChannel> touch_;
    std::shared_ptr<rtc::DataChannel> moves_;
    std::atomic<bool> connected_{false};
    std::atomic<bool> checked_{false};
    std::atomic<bool> ready_{false};
    std::atomic<bool> failed_{false};

    std::mutex controlMutex_;
    std::vector<Bytes> early_;

    mutable std::mutex sendMutex_;
    std::condition_variable wake_;
    VideoPacer pacer_;
    bool stopping_ = false;

    std::mutex audioMutex_;
    rtp::Packetizer audioPacketizer_;

    mutable std::mutex receiveMutex_;
    rtp::VideoReceiver receiver_;
    std::int64_t audioHighest_ = -1;
    ReceiveCounters audioCounters_;

    std::thread signalingThread_;
    std::thread senderThread_;
};

void WebRtcTransport::Impl::start(TransportListener& listener) {
    gate_.open(listener);
    library_->open(*this);
    try {
        createConnection();
        // Antes de ouvir o outro lado: a biblioteca não suporta tratar a resposta enquanto ainda
        // prepara a oferta.
        if (route_.role == Role::Host) {
            connection_->setLocalDescription(rtc::Description::Type::Offer);
        }
        signalingThread_ = std::thread([this] { signalingLoop(); });
        senderThread_ = std::thread([this] { senderLoop(); });
    } catch (const std::exception& error) {
        log::error("webrtc", "falha ao iniciar: {}", error.what());
        fail(Reason::Internal);
    }
}

void WebRtcTransport::Impl::createConnection() {
    useLocalNetworkTimings();
    rtc::Configuration config;
    config.bindAddress = route_.localAddress;
    config.disableAutoNegotiation = true;
    config.maxMessageSize = kMaxControl;
    connection_ = std::make_shared<rtc::PeerConnection>(config);

    connection_->setMediaHandler(std::make_shared<Intake>([library = library_](BytesView packet) {
        library->deliver([&](Impl& self) { self.onPacket(packet); });
    }));
    connection_->onLocalDescription([library = library_](const rtc::Description& description) {
        library->deliver([&](Impl& self) {
            self.signaling_->send(msg::RtcDescription{
                description.type() == rtc::Description::Type::Offer, std::string(description)});
        });
    });
    connection_->onLocalCandidate([library = library_](const rtc::Candidate& candidate) {
        library->deliver([&](Impl& self) {
            self.signaling_->send(msg::RtcCandidate{candidate.candidate(), candidate.mid()});
        });
    });
    connection_->onStateChange([library = library_](rtc::PeerConnection::State state) {
        library->deliver([&](Impl& self) { self.onStateChange(state); });
    });
    for (const TrackSpec& spec : kTracks) {
        const auto feature = featureOf(spec.stream);
        const bool sending = feature && producerOf(*feature) == route_.role;
        tracks_[index(spec.stream)] = connection_->addTrack(describe(spec, sending));
    }
    openChannels();
}

void WebRtcTransport::Impl::openChannels() {
    // Canais combinados de antemão nos dois lados: um par não consegue abrir outros.
    const auto open = [&](const char* label, std::uint16_t id, bool lossy) {
        rtc::DataChannelInit init;
        init.negotiated = true;
        init.id = id;
        if (lossy) {
            init.reliability.unordered = true;
            init.reliability.maxRetransmits = 0;
        }
        auto channel = connection_->createDataChannel(label, init);
        channel->onOpen(
            [library = library_] { library->deliver([](Impl& self) { self.checkReady(); }); });
        return channel;
    };
    control_ = open("control", 0, false);
    touch_ = open("touch", 1, false);
    moves_ = open("touch-move", 2, true);

    // Com onMessage, a biblioteca esvazia a fila em duas threads enquanto o canal abre e pode
    // trocar a ordem das primeiras mensagens. Lendo por aqui, só a thread que recebe mexe na fila.
    const auto listen = [&](const std::shared_ptr<rtc::DataChannel>& channel, auto handle) {
        channel->onAvailable([library = library_, source = channel.get(), handle] {
            // Uma passagem por mensagem: um par que não para de mandar não segura o encerramento.
            bool more = true;
            while (std::exchange(more, false)) {
                library->deliver([&](Impl& self) {
                    const auto message = source->receive();
                    if (!message) return;
                    more = true;
                    if (const auto* data = std::get_if<rtc::binary>(&*message)) {
                        handle(self, toBytes(*data));
                    }
                });
            }
        });
    };
    const auto touch = [](Impl& self, BytesView data) {
        if (data.size() > mux::maxMessageSize(StreamId::Touch)) return;
        self.gate_.deliver([&](TransportListener& listener) { listener.onTouch(data); });
    };
    listen(control_, [](Impl& self, BytesView data) { self.onControl(data); });
    listen(touch_, touch);
    listen(moves_, touch);
}

void WebRtcTransport::Impl::close() {
    {
        std::unique_lock lock(sendMutex_);
        // A despedida e o fechamento do TLS seguem caminhos diferentes. Espera o outro lado fechar
        // primeiro: é o sinal de que ele leu o motivo e não vai tratar o fim como uma queda.
        if (ready_) wake_.wait_for(lock, kFarewell, [this] { return failed_.load(); });
        stopping_ = true;
    }
    wake_.notify_all();
    signaling_->close();
    library_->close();
    gate_.close();
    if (signalingThread_.joinable()) signalingThread_.join();
    if (senderThread_.joinable()) senderThread_.join();
    if (connection_) connection_->close();
}

void WebRtcTransport::Impl::signalingLoop() {
    while (!failed_) {
        const auto message = signaling_->receive(std::nullopt);
        if (!message) return fail(Reason::LinkLost);
        try {
            if (const auto* description = std::get_if<msg::RtcDescription>(&*message)) {
                handle(*description);
            } else if (const auto* candidate = std::get_if<msg::RtcCandidate>(&*message)) {
                addCandidate(rtc::Candidate(candidate->candidate, candidate->mid));
            } else if (const auto* refusal = std::get_if<msg::LinkReject>(&*message)) {
                return fail(refusal->reason);
            } else {
                log::warn("webrtc", "mensagem fora de hora na sinalização");
                return fail(Reason::ProtocolError);
            }
        } catch (const std::exception&) {
            // O texto da exceção pode conter endereços; o registro fica sem ele.
            log::warn("webrtc", "sinalização inválida");
            return fail(Reason::ProtocolError);
        }
    }
}

void WebRtcTransport::Impl::handle(const msg::RtcDescription& description) {
    // Só o Host oferece, e uma única vez: trocar a descrição no meio reabriria a negociação.
    if (description.offer != (route_.role == Role::Device) || connection_->remoteDescription()) {
        throw std::runtime_error("descrição fora de hora");
    }
    rtc::Description remote(description.sdp, description.offer ? rtc::Description::Type::Offer
                                                               : rtc::Description::Type::Answer);
    const std::vector<rtc::Candidate> embedded = remote.extractCandidates();
    connection_->setRemoteDescription(std::move(remote));
    for (const rtc::Candidate& candidate : embedded) addCandidate(candidate);
    if (description.offer) connection_->setLocalDescription(rtc::Description::Type::Answer);
}

void WebRtcTransport::Impl::addCandidate(rtc::Candidate candidate) {
    if (candidate.type() != rtc::Candidate::Type::Host ||
        candidate.transportType() != rtc::Candidate::TransportType::Udp) {
        return;
    }
    // O endereço anunciado não importa: a mídia só pode ir para quem o TLS autenticou.
    candidate.changeAddress(route_.peerAddress);
    connection_->addRemoteCandidate(candidate);
}

void WebRtcTransport::Impl::onStateChange(rtc::PeerConnection::State state) {
    switch (state) {
    case rtc::PeerConnection::State::Connected:
        connected_ = true;
        checkReady();
        break;
    case rtc::PeerConnection::State::Failed:
    case rtc::PeerConnection::State::Closed: fail(Reason::LinkLost); break;
    default: break;
    }
}

bool WebRtcTransport::Impl::pathAllowed() {
    rtc::Candidate local;
    rtc::Candidate remote;
    return connection_->getSelectedCandidatePair(&local, &remote) &&
           local.address() == route_.localAddress && remote.address() == route_.peerAddress;
}

// Só está pronto com comandos e toque abertos e pelo caminho de rede que a pessoa autorizou.
void WebRtcTransport::Impl::checkReady() {
    if (!connected_ || !control_->isOpen() || !touch_->isOpen() || !moves_->isOpen()) return;
    if (checked_.exchange(true)) return;
    if (!pathAllowed()) {
        log::warn("webrtc", "caminho fora da interface autorizada; conexão recusada");
        fail(Reason::LinkLost);
        return;
    }
    const std::lock_guard lock(controlMutex_);
    ready_ = true;
    gate_.deliver([&](TransportListener& listener) {
        listener.onTransportReady();
        for (const Bytes& data : early_) listener.onControl(data);
    });
    early_.clear();
}

void WebRtcTransport::Impl::onControl(BytesView data) {
    const std::lock_guard lock(controlMutex_);
    if (!ready_) {
        // O outro lado ficou pronto antes. Entregar agora faria a resposta se perder.
        if (early_.size() < kMaxEarly) early_.emplace_back(data.begin(), data.end());
        return;
    }
    gate_.deliver([&](TransportListener& listener) { listener.onControl(data); });
}

void WebRtcTransport::Impl::fail(Reason reason) {
    if (failed_.exchange(true)) return;
    signaling_->close();
    // Passar pela trava garante que ninguém perca o aviso entre testar a condição e dormir.
    {
        const std::lock_guard lock(sendMutex_);
    }
    wake_.notify_all();
    gate_.deliver([&](TransportListener& listener) { listener.onTransportClosed(reason); });
}

bool WebRtcTransport::Impl::sendControl(BytesView data) {
    if (!ready_ || failed_) return false;
    try {
        if (control_->bufferedAmount() > kControlStuck) {
            fail(Reason::LinkLost);
            return false;
        }
        control_->send(toBinary(data));
        return true;
    } catch (const std::exception&) {
        return false; // canal fechado entre a verificação e o envio
    }
}

bool WebRtcTransport::Impl::sendFeedback(BytesView data) {
    if (!ready_ || failed_) return false;
    sendPacket(videoIn_, rtp::buildNote(feedbackSsrc(), data));
    return true;
}

bool WebRtcTransport::Impl::sendTouch(BytesView data, bool droppable) {
    if (!ready_ || failed_) return false;
    try {
        const auto& channel = droppable ? moves_ : touch_;
        if (droppable && channel->bufferedAmount() > kTouchPressure) return false;
        channel->send(toBinary(data));
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

// O som sai na hora. O vídeo passa pelo ritmador, que o segura quando a rede não dá conta.
bool WebRtcTransport::Impl::sendMedia(Message&& message) {
    if (!ready_ || failed_) return false;
    if (message.stream == audioOut_) {
        const std::lock_guard lock(audioMutex_);
        sendPacket(audioOut_, audioPacketizer_.packetizeAudio(message));
        return true;
    }
    if (message.stream != videoOut_) return false;
    VideoPacer::Result result{};
    {
        const std::lock_guard lock(sendMutex_);
        result = pacer_.enqueue(std::move(message), now());
    }
    wake_.notify_all();
    if (result == VideoPacer::Result::NeedKeyframe) {
        gate_.deliver([&](TransportListener& listener) { listener.onKeyframeNeeded(videoOut_); });
    }
    return result == VideoPacer::Result::Queued;
}

void WebRtcTransport::Impl::sendPacket(StreamId stream, const Bytes& packet) {
    const auto& track = tracks_[index(stream)];
    try {
        if (track && track->isOpen()) {
            track->send(reinterpret_cast<const std::byte*>(packet.data()), packet.size());
        }
    } catch (const std::exception& error) {
        // A conexão caiu durante o envio; onStateChange cuida do encerramento.
        log::debug("webrtc", "envio interrompido: {}", error.what());
    }
}

void WebRtcTransport::Impl::senderLoop() {
    // As rajadas do vídeo são pequenas e saem a cada um ou dois milissegundos.
    const PreciseWaits waits;
    std::vector<Bytes> batch;
    Micros nextMaintenance = now() + kMaintenance;
    std::unique_lock lock(sendMutex_);
    while (!stopping_ && !failed_) {
        const Micros current = now();
        while (auto packet = pacer_.next(current)) batch.push_back(std::move(*packet));
        lock.unlock();
        for (const Bytes& packet : batch) sendPacket(videoOut_, packet);
        batch.clear();
        if (current >= nextMaintenance) {
            nextMaintenance = current + kMaintenance;
            const std::lock_guard receiving(receiveMutex_);
            receiver_.tick(now());
        }
        lock.lock();
        const Micros idle = std::max(nextMaintenance - now(), Micros{0});
        const Micros wait = std::min(pacer_.waitTime(now()).value_or(idle), idle);
        // Um quadro novo acorda a thread na hora, sem esperar o próximo ciclo.
        if (wait > Micros{0} && !stopping_) wake_.wait_for(lock, wait);
    }
}

void WebRtcTransport::Impl::onPacket(BytesView packet) {
    // Nada é aceito antes de o caminho da mídia ser conferido.
    if (!ready_ || failed_) return;
    if (rtp::isRtcp(packet)) {
        const rtp::Feedback feedback = rtp::parseFeedback(packet);
        if (!feedback.nacks.empty()) {
            {
                const std::lock_guard lock(sendMutex_);
                pacer_.resend(feedback.nacks);
            }
            wake_.notify_all();
        }
        if (feedback.keyframe) {
            gate_.deliver(
                [&](TransportListener& listener) { listener.onKeyframeNeeded(videoOut_); });
        }
        if (!feedback.note.empty()) {
            gate_.deliver([&](TransportListener& listener) { listener.onFeedback(feedback.note); });
        }
        return;
    }
    const auto parsed = rtp::parse(packet);
    if (!parsed) return;
    if (parsed->payloadType == specOf(videoIn_).payloadType) {
        const std::lock_guard lock(receiveMutex_);
        receiver_.receive(packet, now());
    } else if (parsed->payloadType == specOf(audioIn_).payloadType) {
        onAudio(*parsed);
    }
}

void WebRtcTransport::Impl::onAudio(const rtp::Packet& packet) {
    if (packet.payload.empty() || packet.payload.size() > mux::maxMessageSize(audioIn_)) return;
    Message message;
    message.stream = audioIn_;
    message.generation = packet.generation;
    message.captureUs = packet.captureUs;
    message.payload.assign(packet.payload.begin(), packet.payload.end());
    {
        const std::lock_guard lock(receiveMutex_);
        audioCounters_.bytes += packet.payload.size();
        const std::int64_t sequence = rtp::unwrap(packet.sequence, audioHighest_);
        if (sequence > audioHighest_) {
            const std::int64_t gap = audioHighest_ < 0 ? 1 : sequence - audioHighest_;
            audioCounters_.expected += static_cast<std::uint64_t>(gap);
            audioCounters_.lost += static_cast<std::uint64_t>(gap - 1);
            audioHighest_ = sequence;
        } else if (audioCounters_.lost > 0) {
            audioCounters_.lost--; // chegou atrasado, mas chegou
        }
        message.sequence = static_cast<std::uint32_t>(sequence);
    }
    gate_.deliver([&](TransportListener& listener) { listener.onMedia(std::move(message)); });
}

WebRtcTransport::WebRtcTransport(std::unique_ptr<LinkConnection> signaling, LanRoute route)
    : impl_(std::make_unique<Impl>(std::move(signaling), std::move(route))) {}

WebRtcTransport::~WebRtcTransport() {
    close();
}

void WebRtcTransport::start(TransportListener& listener) {
    impl_->start(listener);
}
void WebRtcTransport::close() {
    impl_->close();
}
bool WebRtcTransport::sendControl(BytesView data) {
    return impl_->sendControl(data);
}
bool WebRtcTransport::sendFeedback(BytesView data) {
    return impl_->sendFeedback(data);
}
bool WebRtcTransport::sendTouch(BytesView data, bool droppable) {
    return impl_->sendTouch(data, droppable);
}
bool WebRtcTransport::sendMedia(Message&& message) {
    return impl_->sendMedia(std::move(message));
}
void WebRtcTransport::discard(StreamId stream) {
    impl_->discard(stream);
}
void WebRtcTransport::setTargetBitrate(StreamId stream, std::uint32_t bps) {
    impl_->setTargetBitrate(stream, bps);
}
void WebRtcTransport::setLinkLimit(StreamId stream, LinkLimit limit) {
    impl_->setLinkLimit(stream, limit);
}
Micros WebRtcTransport::backlog(StreamId stream) const {
    return impl_->backlog(stream);
}
SendStats WebRtcTransport::takeSendStats(StreamId stream) {
    return impl_->takeSendStats(stream);
}
ReceiveCounters WebRtcTransport::received(StreamId stream) const {
    return impl_->received(stream);
}
void WebRtcTransport::finish() {
    rtc::Cleanup().wait_for(kFinishLimit);
}

} // namespace md
