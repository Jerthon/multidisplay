#include <QScreen>

#include <QtGui/qscreen_platform.h>

#include "../displays.hpp"
#include "md/windows/win32.hpp"

// O Qt divide as medidas pela escala de cada monitor, e o agente trabalha com os pixels verdadeiros.
NativeDisplay nativeDisplay(const QScreen& screen) {
    const auto* const native = screen.nativeInterface<QNativeInterface::QWindowsScreen>();
    MONITORINFOEXW info{};
    info.cbSize = sizeof info;
    if (native == nullptr || ::GetMonitorInfoW(native->handle(), &info) == 0) {
        return {screen.name(), screen.geometry()};
    }
    const RECT& area = info.rcMonitor;
    return {QString::fromStdWString(md::win::monitorName(info.szDevice)),
            QRectF(area.left, area.top, area.right - area.left, area.bottom - area.top)};
}
