// O som deste computador, pelo mesmo serviço que captura a tela.
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

#import <CoreMedia/CoreMedia.h>

#include "capture.hpp"
#include "md/core/log.hpp"
#include "md/macos/audio.hpp"
#include "md/macos/cf.hpp"
#include "md/media/opus_codec.hpp"
#include "screen_access.hpp"

namespace md {
namespace {

constexpr std::int64_t kRetryNs = static_cast<std::int64_t>(NSEC_PER_SEC);

SCStreamConfiguration* soundOnly() {
    SCStreamConfiguration* configuration = [[SCStreamConfiguration alloc] init];
    configuration.capturesAudio = YES;
    configuration.sampleRate = kSampleRate;
    configuration.channelCount = 2;
    // A voz que o aparelho manda para o cabo virtual voltaria para ele.
    configuration.excludesCurrentProcessAudio = YES;
    // O serviço captura a tela de qualquer jeito. Deste tamanho e neste ritmo, ela não custa nada.
    configuration.width = 2;
    configuration.height = 2;
    configuration.minimumFrameInterval = CMTimeMake(1, 1);
    configuration.showsCursor = NO;
    return configuration;
}

} // namespace

struct DesktopSound::Impl : std::enable_shared_from_this<Impl> {
    enum class State : std::uint8_t { Closed, Changing, Open };

    explicit Impl(Sink callback) : sink(std::move(callback)) {}

    // Qualquer thread. Não espera.
    void want(bool on);

    // Daqui em diante, só na fila.
    void step();
    void open();
    void begin(SCShareableContent* content, NSError* problem);
    void close();
    // A captura `which` não começou ou foi interrompida pelo macOS.
    void ended(std::uint64_t which, NSError* problem);
    void deliver(CMSampleBufferRef sample);

    const dispatch_queue_t queue = dispatch_queue_create(
        "br.multidisplay.som",
        dispatch_queue_attr_make_with_qos_class(DISPATCH_QUEUE_SERIAL_WITH_AUTORELEASE_POOL,
                                                QOS_CLASS_USER_INTERACTIVE, 0));

    std::mutex audience; // garante que nenhum som chegue depois de o objeto público terminar
    Sink sink;

    bool wanted = false;
    bool refused = false; // a pessoa disse não, e insistir repetiria a pergunta
    State state = State::Closed;
    std::uint64_t turn = 0; // muda a cada captura, para os avisos de uma não valerem para a outra
    MDCaptureListener* listener = nil;
    SCStream* stream = nil;
    std::vector<float> mixed;
};

void DesktopSound::Impl::want(bool on) {
    const auto self = shared_from_this();
    dispatch_async(queue, ^{
      self->wanted = on;
      self->refused = false;
      self->step();
    });
}

void DesktopSound::Impl::step() {
    if (state == State::Closed && wanted && !refused) open();
    if (state == State::Open && !wanted) close();
}

void DesktopSound::Impl::open() {
    // Quem pede a permissão é a tela, que vem antes.
    if (!screenAllowed()) {
        refused = true;
        log::warn("som", "falta a permissão de gravar o som deste computador");
        return;
    }
    state = State::Changing;
    ++turn;
    const auto self = shared_from_this();
    [SCShareableContent
        getShareableContentExcludingDesktopWindows:NO
                               onScreenWindowsOnly:YES
                                 completionHandler:^(SCShareableContent* content, NSError* problem) {
                                   dispatch_async(self->queue, ^{
                                     self->begin(content, problem);
                                   });
                                 }];
}

void DesktopSound::Impl::begin(SCShareableContent* content, NSError* problem) {
    const std::uint64_t mine = turn;
    // O som é o de todos os programas, qualquer que seja a tela.
    SCDisplay* display = capture::displayIn(content, CGMainDisplayID());
    if (display == nil) return ended(mine, problem);
    const std::weak_ptr<Impl> weak = weak_from_this();
    listener = [[MDCaptureListener alloc]
        initWithSample:[weak](CMSampleBufferRef sample, SCStreamOutputType type) {
            const auto self = weak.lock();
            if (self && type == SCStreamOutputTypeAudio) self->deliver(sample);
        }
        stopped:[weak, mine](NSError* failure) {
            const auto self = weak.lock();
            if (!self) return;
            dispatch_async(self->queue, ^{
              self->ended(mine, failure);
            });
        }];
    SCContentFilter* filter = [[SCContentFilter alloc] initWithDisplay:display
                                                      excludingWindows:@[]];
    stream = [[SCStream alloc] initWithFilter:filter configuration:soundOnly() delegate:listener];
    // Sem quem receba as imagens, o macOS reclama de cada uma no registro do sistema.
    for (const SCStreamOutputType type : {SCStreamOutputTypeScreen, SCStreamOutputTypeAudio}) {
        [stream addStreamOutput:listener type:type sampleHandlerQueue:queue error:nil];
    }
    const auto self = shared_from_this();
    [stream startCaptureWithCompletionHandler:^(NSError* failure) {
      dispatch_async(self->queue, ^{
        if (failure != nil) return self->ended(mine, failure);
        if (self->turn != mine) return;
        self->state = State::Open;
        self->step();
      });
    }];
}

void DesktopSound::Impl::close() {
    state = State::Changing;
    ++turn;
    const auto self = shared_from_this();
    [stream stopCaptureWithCompletionHandler:^(NSError*) {
      dispatch_async(self->queue, ^{
        self->stream = nil;
        self->listener = nil;
        self->state = State::Closed;
        self->step();
      });
    }];
}

void DesktopSound::Impl::ended(std::uint64_t which, NSError* problem) {
    if (which != turn) return;
    ++turn;
    stream = nil;
    listener = nil;
    state = State::Closed;
    if (!wanted) return;
    const Reason reason = capture::reasonOf(problem);
    log::warn("som", "o macOS não entrega o som deste computador ({})", problem.code);
    refused = reason == Reason::PermissionDenied || reason == Reason::Revoked;
    if (refused) return;
    // A tela principal pode ter sido trocada, e daqui a pouco a nova já é conhecida.
    const auto self = shared_from_this();
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, kRetryNs), queue, ^{
      self->step();
    });
}

void DesktopSound::Impl::deliver(CMSampleBufferRef sample) {
    struct {
        AudioBufferList list;
        AudioBuffer second; // o canal direito, que o macOS costuma mandar separado
    } channels{};
    CMBlockBufferRef memory = nullptr;
    if (CMSampleBufferGetAudioBufferListWithRetainedBlockBuffer(
            sample, nullptr, &channels.list, sizeof channels, nullptr, nullptr, 0, &memory) !=
        noErr) {
        return;
    }
    const cf::Owned<CMBlockBufferRef> held(memory);
    const AudioBuffer& first = channels.list.mBuffers[0];
    const std::size_t stride = std::max<std::size_t>(first.mNumberChannels, 1);
    const auto* left = static_cast<const float*>(first.mData);
    const auto* right = channels.list.mNumberBuffers > 1
                            ? static_cast<const float*>(channels.second.mData)
                            : left + (stride - 1);
    const std::size_t count = first.mDataByteSize / sizeof(float) / stride;
    mixed.resize(count * 2);
    for (std::size_t i = 0; i < count; ++i) {
        mixed[2 * i] = left[i * stride];
        mixed[2 * i + 1] = right[i * stride];
    }
    const std::lock_guard lock(audience);
    if (sink) sink(mixed);
}

DesktopSound::DesktopSound(Sink sink) : impl_(std::make_shared<Impl>(std::move(sink))) {}

DesktopSound::~DesktopSound() {
    {
        const std::lock_guard lock(impl_->audience);
        impl_->sink = nullptr;
    }
    impl_->want(false);
}

void DesktopSound::setActive(bool active) {
    impl_->want(active);
}

} // namespace md
