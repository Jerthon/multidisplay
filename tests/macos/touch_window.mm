// Janela de ensaio: cobre a tela pedida com quatro cores e conta o que o mouse faz nela, uma linha por vez.
// Uso: touch_window <número da tela no macOS>
#include <cstdio>
#include <cstdlib>
#include <thread>

#import <AppKit/AppKit.h>
#include <unistd.h>

@interface MDTouchView : NSView
@end

@implementation MDTouchView

// O começo no alto, como na tela do aparelho.
- (BOOL)isFlipped {
    return YES;
}

// Sem isto, o primeiro clique em um programa que não está na frente só o traria para ela.
- (BOOL)acceptsFirstMouse:(NSEvent*)__unused event {
    return YES;
}

- (void)drawRect:(NSRect)__unused dirty {
    constexpr CGFloat kFull = 200.0 / 255;
    const NSSize half = NSMakeSize(NSWidth(self.bounds) / 2, NSHeight(self.bounds) / 2);
    NSArray<NSColor*>* colors = @[
        [NSColor colorWithSRGBRed:kFull green:0 blue:0 alpha:1],
        [NSColor colorWithSRGBRed:0 green:kFull blue:0 alpha:1],
        [NSColor colorWithSRGBRed:0 green:0 blue:kFull alpha:1],
        [NSColor colorWithSRGBRed:kFull green:kFull blue:kFull alpha:1]
    ];
    for (NSUInteger i = 0; i < colors.count; ++i) {
        const bool right = i % 2 == 1;
        const bool below = i >= 2;
        [colors[i] setFill];
        NSRectFill(NSMakeRect(right ? half.width : 0, below ? half.height : 0, half.width,
                              half.height));
    }
}

- (void)tell:(const char*)what event:(NSEvent*)event {
    const NSPoint at = [self convertPoint:event.locationInWindow fromView:nil];
    std::printf("%s %.2f %.2f\n", what, at.x, at.y);
    std::fflush(stdout);
}

- (void)mouseDown:(NSEvent*)event {
    [self tell:"apertou" event:event];
}

- (void)mouseDragged:(NSEvent*)event {
    [self tell:"arrastou" event:event];
}

- (void)mouseUp:(NSEvent*)event {
    [self tell:"soltou" event:event];
}

- (void)scrollWheel:(NSEvent*)event {
    std::printf("rolou %.2f %.2f\n", event.scrollingDeltaX, event.scrollingDeltaY);
    std::fflush(stdout);
}

@end

namespace {

void cover(NSWindow* window, unsigned int display) {
    for (NSScreen* screen in NSScreen.screens) {
        NSNumber* number = screen.deviceDescription[@"NSScreenNumber"];
        if (number.unsignedIntValue != display) continue;
        [window setFrame:screen.frame display:YES];
        [window orderFrontRegardless];
        std::printf("janela %.2f %.2f\n", NSWidth(screen.frame), NSHeight(screen.frame));
        std::fflush(stdout);
    }
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 2) return 2;
    const auto display = static_cast<unsigned int>(std::strtoul(argv[1], nullptr, 10));
    // Se o ensaio cair, ninguém mais tiraria esta janela da frente de tudo.
    std::thread([] {
        char next = 0;
        while (::read(STDIN_FILENO, &next, sizeof next) > 0) {}
        ::_exit(0);
    }).detach();
    @autoreleasepool {
        [NSApplication sharedApplication];
        [NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];
        NSWindow* window = [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, 100, 100)
                                                       styleMask:NSWindowStyleMaskBorderless
                                                         backing:NSBackingStoreBuffered
                                                           defer:NO];
        window.releasedWhenClosed = NO;
        window.level = NSScreenSaverWindowLevel;
        window.contentView = [[MDTouchView alloc] init];
        cover(window, display);
        [NSNotificationCenter.defaultCenter
            addObserverForName:NSApplicationDidChangeScreenParametersNotification
                        object:nil
                         queue:nil
                    usingBlock:^(NSNotification*) {
                      cover(window, display);
                    }];
        [NSApp run];
    }
    return 0;
}
