#include <QScreen>

#include "../displays.hpp"

// No Wayland, o Qt já usa os nomes e as coordenadas da área de trabalho.
NativeDisplay nativeDisplay(const QScreen& screen) {
    return {screen.name(), screen.geometry()};
}
