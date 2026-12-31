#include "capture.hpp"

#include <memory>
#include <utility>

#include "screen_access.hpp"

@implementation MDCaptureListener {
    std::function<void(CMSampleBufferRef, SCStreamOutputType)> _sample;
    std::function<void(NSError*)> _stopped;
}

- (instancetype)initWithSample:(std::function<void(CMSampleBufferRef, SCStreamOutputType)>)sample
                       stopped:(std::function<void(NSError*)>)stopped {
    self = [super init];
    if (self != nil) {
        _sample = std::move(sample);
        _stopped = std::move(stopped);
    }
    return self;
}

- (void)stream:(SCStream*)__unused stream
    didOutputSampleBuffer:(CMSampleBufferRef)sampleBuffer
                   ofType:(SCStreamOutputType)type {
    _sample(sampleBuffer, type);
}

- (void)stream:(SCStream*)__unused stream didStopWithError:(NSError*)error {
    _stopped(error);
}

@end

namespace md {

Reason capture::reasonOf(NSError* error) {
    if (![error.domain isEqualToString:SCStreamErrorDomain]) return Reason::Internal;
    switch (error.code) {
    case SCStreamErrorUserDeclined: return Reason::PermissionDenied;
    case SCStreamErrorUserStopped: return Reason::Revoked; // pelo indicador na barra de menus
    default: return Reason::Internal;
    }
}

SCDisplay* capture::displayIn(SCShareableContent* content, CGDirectDisplayID display) {
    for (SCDisplay* candidate in content.displays) {
        if (candidate.displayID == display) return candidate;
    }
    return nil;
}

bool screenAllowed() {
    return CGPreflightScreenCaptureAccess();
}

std::shared_ptr<const std::atomic<ScreenAccess>> askScreenAccess() {
    const auto answer = std::make_shared<std::atomic<ScreenAccess>>(ScreenAccess::Asked);
    // Em um programa sem janelas, é isto que o liga ao serviço de telas. Sem essa ligação, o
    // ScreenCaptureKit encerra o processo.
    (void)CGMainDisplayID();
    if (!screenAllowed()) {
        // A janela do sistema só aparece na primeira vez. Depois, a resposta muda nos ajustes.
        (void)CGRequestScreenCaptureAccess();
        *answer = ScreenAccess::Refused;
        return answer;
    }
    @autoreleasepool {
        [SCShareableContent
            getShareableContentExcludingDesktopWindows:NO
                                   onScreenWindowsOnly:YES
                                     completionHandler:^(SCShareableContent*, NSError* error) {
                                       const bool refused =
                                           capture::reasonOf(error) == Reason::PermissionDenied;
                                       *answer = error == nil ? ScreenAccess::Granted
                                                 : refused    ? ScreenAccess::Refused
                                                              : ScreenAccess::Failed;
                                     }];
    }
    return answer;
}

} // namespace md
