// Bloqueio da tela, troca de conta, suspensão e saída, contados pelo Windows a uma janela que ninguém vê.
#include "md/system/session_watch.hpp"

#include <future>
#include <thread>
#include <utility>

#include <windows.h>
#include <wtsapi32.h>

#include "md/core/log.hpp"

namespace md {
namespace {

constexpr const wchar_t* kClass = L"MultiDisplay.sessao";

// O que a janela sabe da sessão.
struct State {
    const std::function<void(Presence)>& changed;
    bool locked = false;
    bool connected = true; // esta conta é a que está diante do computador
    bool sleeping = false;
    bool ending = false;
    Presence reported = Presence::Here;

    void report() {
        const Presence now = !connected || sleeping || ending ? Presence::Away
                             : locked                         ? Presence::Locked
                                                              : Presence::Here;
        if (std::exchange(reported, now) != now) changed(now);
    }

    // O agente pode começar com a tela já bloqueada, e disso não vem aviso.
    void refresh() {
        wchar_t* raw = nullptr;
        DWORD size = 0;
        if (::WTSQuerySessionInformationW(WTS_CURRENT_SERVER_HANDLE, WTS_CURRENT_SESSION,
                                          WTSSessionInfoEx, &raw, &size) == 0) {
            return;
        }
        const auto& info = *reinterpret_cast<const WTSINFOEXW*>(raw);
        if (size >= sizeof info && info.Level == 1) {
            locked = info.Data.WTSInfoExLevel1.SessionFlags == WTS_SESSIONSTATE_LOCK;
            connected = info.Data.WTSInfoExLevel1.SessionState == WTSActive;
        }
        ::WTSFreeMemory(raw);
        report();
    }

    void session(WPARAM event) {
        switch (event) {
        case WTS_SESSION_LOCK: locked = true; break;
        case WTS_SESSION_UNLOCK: locked = false; break;
        case WTS_CONSOLE_CONNECT:
        case WTS_REMOTE_CONNECT: connected = true; break;
        case WTS_CONSOLE_DISCONNECT:
        case WTS_REMOTE_DISCONNECT: connected = false; break;
        default: return;
        }
        report();
    }

    void power(WPARAM event) {
        if (event == PBT_APMSUSPEND) {
            sleeping = true;
        } else if (event == PBT_APMRESUMEAUTOMATIC || event == PBT_APMRESUMESUSPEND) {
            sleeping = false;
        } else {
            return;
        }
        report();
    }
};

LRESULT CALLBACK handle(HWND window, UINT message, WPARAM first, LPARAM second) {
    auto* const state = reinterpret_cast<State*>(::GetWindowLongPtrW(window, GWLP_USERDATA));
    if (state != nullptr) {
        switch (message) {
        case WM_WTSSESSION_CHANGE: state->session(first); return 0;
        case WM_POWERBROADCAST: state->power(first); return TRUE;
        case WM_ENDSESSION:
            // Assim que isto volta, o Windows encerra o agente.
            state->ending = first != FALSE;
            state->report();
            return 0;
        case WM_DESTROY: ::PostQuitMessage(0); return 0;
        default: break;
        }
    }
    return ::DefWindowProcW(window, message, first, second);
}

} // namespace

struct SessionWatch::Impl {
    explicit Impl(std::function<void(Presence)> callback)
        : changed(std::move(callback)), window(created.get_future()), thread([this] { run(); }) {}
    ~Impl() {
        ::PostMessageW(window.get(), WM_CLOSE, 0, 0);
        thread.join();
    }
    void run();

    const std::function<void(Presence)> changed;
    std::promise<HWND> created;
    std::future<HWND> window;
    std::thread thread; // por último: usa os anteriores
};

SessionWatch::SessionWatch(std::function<void(Presence)> changed)
    : impl_(std::make_unique<Impl>(std::move(changed))) {}
SessionWatch::~SessionWatch() = default;

void SessionWatch::Impl::run() {
    State state{changed};
    WNDCLASSW type{};
    type.lpfnWndProc = handle;
    type.hInstance = ::GetModuleHandleW(nullptr);
    type.lpszClassName = kClass;
    ::RegisterClassW(&type);
    // Nunca é mostrada. Uma janela só de mensagens não receberia o aviso de saída do Windows.
    HWND own = ::CreateWindowExW(0, kClass, L"MultiDisplay", WS_OVERLAPPED, 0, 0, 0, 0, nullptr,
                                 nullptr, type.hInstance, nullptr);
    if (own == nullptr) {
        log::warn("sistema", "o Windows não avisará do bloqueio de tela ({})", ::GetLastError());
        created.set_value(nullptr);
        return;
    }
    ::SetWindowLongPtrW(own, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(&state));
    ::WTSRegisterSessionNotification(own, NOTIFY_FOR_THIS_SESSION);
    const HPOWERNOTIFY power =
        ::RegisterSuspendResumeNotification(own, DEVICE_NOTIFY_WINDOW_HANDLE);
    created.set_value(own);
    state.refresh();
    MSG message{};
    while (::GetMessageW(&message, nullptr, 0, 0) > 0) ::DispatchMessageW(&message);
    if (power != nullptr) ::UnregisterSuspendResumeNotification(power);
}

} // namespace md
