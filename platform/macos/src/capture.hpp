// O que a captura da tela e a do som dividem no ScreenCaptureKit. Só serve a arquivos em Objective-C++.
#pragma once

#include <functional>

#import <ScreenCaptureKit/ScreenCaptureKit.h>

#include "md/core/types.hpp"

// Repassa o que uma captura entrega: o ScreenCaptureKit só sabe chamar objetos do Objective-C.
@interface MDCaptureListener : NSObject <SCStreamOutput, SCStreamDelegate>
- (instancetype)initWithSample:(std::function<void(CMSampleBufferRef, SCStreamOutputType)>)sample
                       stopped:(std::function<void(NSError*)>)stopped;
@end

namespace md::capture {

// O que uma falha do ScreenCaptureKit quer dizer para a pessoa.
[[nodiscard]] Reason reasonOf(NSError* error);
// Nulo enquanto o ScreenCaptureKit não conhece a tela.
[[nodiscard]] SCDisplay* displayIn(SCShareableContent* content, CGDirectDisplayID display);

} // namespace md::capture
