#include <QScreen>

#include "../displays.hpp"
#include "md/macos/displays.hpp"

// O Qt só conta o nome comercial da tela, igual para duas do mesmo modelo. O lugar delas é que não se
// repete.
NativeDisplay nativeDisplay(const QScreen& screen) {
    const QRect place = screen.geometry();
    for (const CGDirectDisplayID id : md::displays::active()) {
        const md::RectF area = md::displays::areaOf(id);
        if (QRectF(area.x, area.y, area.width, area.height).toRect() == place) {
            return {QString::fromStdString(md::displays::nameOf(id)), place};
        }
    }
    return {screen.name(), place};
}
