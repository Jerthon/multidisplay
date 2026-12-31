// Segura a tela virtual de um aparelho enquanto o agente quiser. Uma tela que trocou de modo só some
// quando o processo que a criou termina, e por isso cada uma tem o seu. Chamado com "muda", faz uma mudança
// nas telas e termina: ver displays::change().
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

#import <CoreGraphics/CoreGraphics.h>
#import <Foundation/Foundation.h>
#include <unistd.h>

#include "display_protocol.hpp"
#include "md/macos/cf.hpp"
#include "md/macos/displays.hpp"
#include "virtual_display_api.hpp"

namespace {

namespace cf = md::cf;
namespace displays = md::displays;
using md::holder::Reply;
using md::holder::Request;

constexpr std::chrono::milliseconds kBirthLimit{5'000};
constexpr std::chrono::milliseconds kModesLimit{3'000};
constexpr std::chrono::milliseconds kChangeLimit{3'000};
constexpr double kRefresh = 60.0;
// Cem pontos por polegada. Com um tamanho de monitor comum, o macOS também oferece o dobro da nitidez.
constexpr double kMillimetersPerPoint = 0.254;

// Espera sem prender o laço de eventos, por onde o sistema conta a este processo o que mudou. Uma tela
// recém-criada só aparece para quem pede a lista outra vez.
template <class F>
bool within(std::chrono::milliseconds limit, F done) {
    const auto end = std::chrono::steady_clock::now() + limit;
    while (true) {
        (void)displays::online();
        if (done()) return true;
        if (std::chrono::steady_clock::now() > end) return false;
        CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.01, false);
        ::usleep(15'000);
    }
}

bool contains(const std::vector<CGDirectDisplayID>& list, CGDirectDisplayID display) {
    return std::ranges::find(list, display) != list.end();
}

// Uma tela nova pode nascer repetindo outra, ou repetida por ela.
void standAlone(CGDirectDisplayID display) {
    std::vector<displays::Change> changes;
    for (const CGDirectDisplayID other : displays::online()) {
        const CGDirectDisplayID source = CGDisplayMirrorsDisplay(other);
        if (source != kCGNullDirectDisplay && (other == display || source == display)) {
            changes.push_back({displays::ChangeKind::Alone, other});
        }
    }
    if (!changes.empty()) (void)displays::change(changes);
}

struct Mode {
    cf::Owned<CGDisplayModeRef> mode;
    double scale = 1.0;
};

bool sized(CGDisplayModeRef mode, const Request& wanted) {
    return CGDisplayModeGetPixelWidth(mode) == static_cast<std::size_t>(wanted.width) &&
           CGDisplayModeGetPixelHeight(mode) == static_cast<std::size_t>(wanted.height);
}

// Os modos com exatamente os pixels pedidos, um para cada escala.
std::vector<Mode> modesOf(CGDirectDisplayID display, const Request& wanted) {
    // Sem isto, a lista omite os que usam mais de um pixel por ponto.
    const auto options =
        cf::dictionary({{kCGDisplayShowDuplicateLowResolutionModes, kCFBooleanTrue}});
    const cf::Owned<CFArrayRef> all(CGDisplayCopyAllDisplayModes(display, options.get()));
    const CFIndex count = all ? CFArrayGetCount(all.get()) : 0;
    std::vector<Mode> found;
    for (CFIndex i = 0; i < count; ++i) {
        const void* item = CFArrayGetValueAtIndex(all.get(), i);
        auto* mode = static_cast<CGDisplayModeRef>(const_cast<void*>(item));
        const std::size_t points = CGDisplayModeGetWidth(mode);
        if (points == 0 || !sized(mode, wanted)) continue;
        const double scale = wanted.width / static_cast<double>(points);
        const auto same = [&](const Mode& other) { return std::abs(other.scale - scale) < 0.01; };
        if (std::ranges::any_of(found, same)) continue;
        CFRetain(mode);
        found.push_back({cf::Owned<CGDisplayModeRef>(mode), scale});
    }
    std::ranges::sort(found, {}, &Mode::scale);
    return found;
}

// A tela deste processo.
class Holder {
  public:
    explicit Holder(unsigned int number) : number_(number) {}
    [[nodiscard]] Reply show(const Request& wanted);

  private:
    [[nodiscard]] bool create(const Request& wanted);
    [[nodiscard]] bool offer(const Request& wanted);
    void select(const std::vector<Mode>& modes, const Request& wanted) const;

    const unsigned int number_; // do aparelho
    CGVirtualDisplay* display_ = nil;
    std::int32_t longest_ = 0; // o maior lado que a tela comporta
    md::Size offered_;         // o tamanho dos modos que ela tem
};

bool Holder::create(const Request& wanted) {
    CGVirtualDisplayDescriptor* descriptor =
        [[NSClassFromString(@"CGVirtualDisplayDescriptor") alloc] init];
    descriptor.queue = dispatch_queue_create("br.multidisplay.tela", DISPATCH_QUEUE_SERIAL);
    descriptor.name =
        number_ == 1 ? @"MultiDisplay" : [NSString stringWithFormat:@"MultiDisplay %u", number_];
    // Cabe nos dois sentidos: girar o aparelho só troca o modo, e as janelas continuam nela.
    longest_ = std::max(wanted.width, wanted.height);
    descriptor.maxPixelsWide = static_cast<unsigned int>(longest_);
    descriptor.maxPixelsHigh = static_cast<unsigned int>(longest_);
    descriptor.sizeInMillimeters = CGSizeMake(wanted.width / 2.0 * kMillimetersPerPoint,
                                              wanted.height / 2.0 * kMillimetersPerPoint);
    // As cores do sRGB, que são as do vídeo.
    descriptor.redPrimary = CGPointMake(0.640, 0.330);
    descriptor.greenPrimary = CGPointMake(0.300, 0.600);
    descriptor.bluePrimary = CGPointMake(0.150, 0.060);
    descriptor.whitePoint = CGPointMake(0.3127, 0.3290);
    descriptor.vendorID = displays::kVendor;
    descriptor.productID = displays::kModel;
    descriptor.serialNum = number_;
    display_ = [[NSClassFromString(@"CGVirtualDisplay") alloc] initWithDescriptor:descriptor];
    return display_ != nil && offer(wanted);
}

// Oferece o tamanho nas duas escalas. O sentido contrário fica de fora: com os dois na lista, o macOS recusa
// a troca de um para o outro. Quando o que está em uso sai dela, ele passa sozinho para um dos novos.
bool Holder::offer(const Request& wanted) {
    const auto mode = [](std::int32_t width, std::int32_t height) {
        return [[NSClassFromString(@"CGVirtualDisplayMode") alloc]
            initWithWidth:static_cast<unsigned int>(width)
                   height:static_cast<unsigned int>(height)
              refreshRate:kRefresh];
    };
    const std::int32_t width = wanted.width;
    const std::int32_t height = wanted.height;
    CGVirtualDisplaySettings* settings =
        [[NSClassFromString(@"CGVirtualDisplaySettings") alloc] init];
    settings.modes = @[ mode(width, height), mode(width / 2, height / 2) ];
    settings.hiDPI = 1;
    const BOOL applied = [display_ applySettings:settings];
    if (!applied) return false;
    offered_ = {width, height};
    return true;
}

// O macOS lembra o último modo de cada tela e pode começar por outro, com menos pixels.
void Holder::select(const std::vector<Mode>& modes, const Request& wanted) const {
    if (modes.empty()) return;
    const CGDirectDisplayID display = display_.displayID;
    const Mode& chosen = *std::ranges::min_element(
        modes, {}, [&](const Mode& mode) { return std::abs(mode.scale - wanted.scale); });
    const auto inUse = [&] {
        const cf::Owned<CGDisplayModeRef> now(CGDisplayCopyDisplayMode(display));
        return now && sized(now.get(), wanted) &&
               CGDisplayModeGetWidth(now.get()) == CGDisplayModeGetWidth(chosen.mode.get());
    };
    if (inUse()) return;
    const auto points = static_cast<std::int32_t>(CGDisplayModeGetWidth(chosen.mode.get()));
    if (displays::change(
            {{displays::ChangeKind::Mode, display, wanted.width, wanted.height, points}})) {
        (void)within(kChangeLimit, inUse);
    }
}

Reply Holder::show(const Request& wanted) {
    const bool born = display_ == nil;
    // Maior do que ela comporta, só em uma tela nova, de outro processo.
    if (born ? !create(wanted) : std::max(wanted.width, wanted.height) > longest_) return {};
    const CGDirectDisplayID display = display_.displayID;
    const bool alone = within(kBirthLimit, [&] {
        standAlone(display);
        return contains(displays::active(), display) && !CGDisplayIsInMirrorSet(display);
    });
    if (!alone) return {};
    if (offered_ != md::Size{wanted.width, wanted.height} && !offer(wanted)) return {};
    std::vector<Mode> modes;
    (void)within(kModesLimit, [&] {
        modes = modesOf(display, wanted);
        return !modes.empty();
    });
    select(modes, wanted);

    // O que vale é como ela ficou, e não o que foi pedido.
    const md::RectF area = displays::areaOf(display);
    if (area.width < 1 || std::abs(wanted.height * area.width - wanted.width * area.height) >
                              std::max(wanted.width, wanted.height)) {
        return {};
    }
    Reply reply;
    reply.display = display;
    reply.scale = wanted.width / area.width;
    for (const Mode& mode : modes) {
        if (reply.count < reply.scales.size()) reply.scales[reply.count++] = mode.scale;
    }
    if (reply.count == 0) reply.scales[reply.count++] = reply.scale;
    return reply;
}

void answer(CFFileDescriptorRef channel, CFOptionFlags /*ready*/, void* context) {
    @autoreleasepool {
        Request request;
        // O agente dispensou a tela ou terminou. Sair daqui é o que a remove.
        if (!md::holder::receive(STDIN_FILENO, request)) ::_exit(0);
        if (!md::holder::send(STDOUT_FILENO, static_cast<Holder*>(context)->show(request))) {
            ::_exit(0);
        }
    }
    CFFileDescriptorEnableCallBacks(channel, kCFFileDescriptorReadCallBack);
}

bool apply(CGDisplayConfigRef config, const displays::Change& change) {
    switch (change.kind) {
    case displays::ChangeKind::Alone:
        return CGConfigureDisplayMirrorOfDisplay(config, change.display, kCGNullDirectDisplay) ==
               kCGErrorSuccess;
    case displays::ChangeKind::Place:
        return CGConfigureDisplayOrigin(config, change.display, change.first, change.second) ==
               kCGErrorSuccess;
    case displays::ChangeKind::Mode: {
        const std::vector<Mode> modes = modesOf(change.display, {change.first, change.second});
        const auto wanted = std::ranges::find_if(modes, [&](const Mode& mode) {
            return CGDisplayModeGetWidth(mode.mode.get()) ==
                   static_cast<std::size_t>(change.points);
        });
        return wanted != modes.end() &&
               CGConfigureDisplayWithDisplayMode(config, change.display, wanted->mode.get(),
                                                 nullptr) == kCGErrorSuccess;
    }
    }
    return false;
}

// Valem até a pessoa sair da conta, para a disposição que ela mesma escolheu continuar guardada.
bool applyAll(const std::vector<displays::Change>& changes) {
    CGDisplayConfigRef config = nullptr;
    if (CGBeginDisplayConfiguration(&config) != kCGErrorSuccess) return false;
    if (!std::ranges::all_of(changes, [&](const auto& change) { return apply(config, change); })) {
        CGCancelDisplayConfiguration(config);
        return false;
    }
    return CGCompleteDisplayConfiguration(config, kCGConfigureForSession) == kCGErrorSuccess;
}

// Cinco números por mudança, na ordem dos campos.
std::vector<displays::Change> changesIn(std::span<char*> arguments) {
    std::vector<displays::Change> changes;
    for (; arguments.size() >= 5; arguments = arguments.subspan(5)) {
        const auto number = [&](std::size_t at) {
            return std::strtoll(arguments[at], nullptr, 10);
        };
        changes.push_back({static_cast<displays::ChangeKind>(number(0)),
                           static_cast<CGDirectDisplayID>(number(1)),
                           static_cast<std::int32_t>(number(2)),
                           static_cast<std::int32_t>(number(3)),
                           static_cast<std::int32_t>(number(4))});
    }
    return changes;
}

} // namespace

int main(int argc, char** argv) {
    if (argc > 2 && std::string_view(argv[1]) == md::holder::kChange) {
        const std::span arguments(argv, static_cast<std::size_t>(argc));
        @autoreleasepool {
            return applyAll(changesIn(arguments.subspan(2))) ? 0 : 1;
        }
    }
    const long number = argc == 2 ? std::strtol(argv[1], nullptr, 10) : 0;
    if (number < 1) {
        std::fputs("Este programa segura a tela de um aparelho, e quem o chama é o agente do "
                   "MultiDisplay.\n",
                   stderr);
        return 2;
    }
    Holder holder(static_cast<unsigned int>(number));
    const CFFileDescriptorContext context{0, &holder, nullptr, nullptr, nullptr};
    const cf::Owned<CFFileDescriptorRef> channel(
        CFFileDescriptorCreate(nullptr, STDIN_FILENO, false, answer, &context));
    if (!channel) return 1;
    const cf::Owned<CFRunLoopSourceRef> source(
        CFFileDescriptorCreateRunLoopSource(nullptr, channel.get(), 0));
    CFRunLoopAddSource(CFRunLoopGetMain(), source.get(), kCFRunLoopDefaultMode);
    CFFileDescriptorEnableCallBacks(channel.get(), kCFFileDescriptorReadCallBack);
    CFRunLoopRun();
    return 0;
}
