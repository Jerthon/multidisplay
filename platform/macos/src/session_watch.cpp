// Bloqueio da tela, troca de usuário e suspensão, contados pelo serviço de telas e pelo IOKit.
#include "md/system/session_watch.hpp"

#include <cstdint>
#include <utility>

#include <CoreGraphics/CoreGraphics.h>
#include <IOKit/IOMessage.h>
#include <IOKit/pwr_mgt/IOPMLib.h>
#include <dispatch/dispatch.h>

#include "md/macos/cf.hpp"

namespace md {
namespace {

// O macOS só avisa do bloqueio a programas com laço de eventos, e o agente não tem um. Perguntar custa
// quase nada.
constexpr std::uint64_t kLookNs = 500 * NSEC_PER_MSEC;

// O tipo não é documentado: aceita booleano e número.
bool isTrue(CFTypeRef value) {
    if (value == nullptr) return false;
    if (CFGetTypeID(value) == CFBooleanGetTypeID()) {
        return CFBooleanGetValue(static_cast<CFBooleanRef>(value)) != 0;
    }
    std::int32_t number = 0;
    return CFGetTypeID(value) == CFNumberGetTypeID() &&
           CFNumberGetValue(static_cast<CFNumberRef>(value), kCFNumberSInt32Type, &number) != 0 &&
           number != 0;
}

} // namespace

struct SessionWatch::Impl {
    explicit Impl(std::function<void(Presence)> callback);
    ~Impl();
    Impl(const Impl&) = delete;
    Impl& operator=(const Impl&) = delete;

    // Só na fila, que é a thread de observação.
    void look();
    void report();
    static void power(void* context, io_service_t service, std::uint32_t message, void* argument);

    const std::function<void(Presence)> changed;
    dispatch_queue_t queue = dispatch_queue_create("br.multidisplay.sessao", DISPATCH_QUEUE_SERIAL);
    dispatch_source_t timer = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, queue);
    IONotificationPortRef port = nullptr;
    io_object_t notifier = IO_OBJECT_NULL;
    io_connect_t root = IO_OBJECT_NULL; // vazio quando o macOS não avisa da suspensão

    bool active = true;
    bool locked = false;
    bool sleeping = false;
    Presence reported = Presence::Here;
};

SessionWatch::Impl::Impl(std::function<void(Presence)> callback) : changed(std::move(callback)) {
    root = IORegisterForSystemPower(this, &port, power, &notifier);
    if (root != IO_OBJECT_NULL) IONotificationPortSetDispatchQueue(port, queue);
    dispatch_source_set_timer(timer, DISPATCH_TIME_NOW, kLookNs, kLookNs / 10);
    dispatch_source_set_event_handler(timer, ^{
      look();
    });
    dispatch_resume(timer);
}

SessionWatch::Impl::~Impl() {
    // Dentro da fila, nenhum aviso está no meio do caminho.
    dispatch_sync(queue, ^{
      dispatch_source_cancel(timer);
      if (root == IO_OBJECT_NULL) return;
      IODeregisterForSystemPower(&notifier);
      IOServiceClose(root);
      IONotificationPortDestroy(port);
    });
    dispatch_release(timer);
    dispatch_release(queue);
}

void SessionWatch::Impl::look() {
    const cf::Owned<CFDictionaryRef> session(CGSessionCopyCurrentDictionary());
    const auto flag = [&session](CFStringRef name) {
        return session && isTrue(CFDictionaryGetValue(session.get(), name));
    };
    active = flag(kCGSessionOnConsoleKey);
    locked = flag(CFSTR("CGSSessionScreenIsLocked"));
    report();
}

void SessionWatch::Impl::report() {
    const Presence now = !active || sleeping ? Presence::Away
                         : locked            ? Presence::Locked
                                             : Presence::Here;
    if (std::exchange(reported, now) != now) changed(now);
}

void SessionWatch::Impl::power(void* context, io_service_t /*service*/, std::uint32_t message,
                               void* argument) {
    auto& self = *static_cast<Impl*>(context);
    if (message == kIOMessageSystemWillSleep) {
        self.sleeping = true;
        self.report();
    }
    // O macOS espera esta resposta para dormir, por no máximo trinta segundos.
    if (message == kIOMessageSystemWillSleep || message == kIOMessageCanSystemSleep) {
        IOAllowPowerChange(self.root, reinterpret_cast<long>(argument));
    }
    if (message == kIOMessageSystemHasPoweredOn) {
        self.sleeping = false;
        self.look();
    }
}

SessionWatch::SessionWatch(std::function<void(Presence)> changed)
    : impl_(std::make_unique<Impl>(std::move(changed))) {}
SessionWatch::~SessionWatch() = default;

} // namespace md
