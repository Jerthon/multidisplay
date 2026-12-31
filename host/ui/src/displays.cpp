#include "displays.hpp"

#include <QGuiApplication>
#include <QScreen>

Displays::Displays(QObject* parent) : QObject(parent) {
    for (QScreen* screen : QGuiApplication::screens()) watch(screen);
    connect(qGuiApp, &QGuiApplication::screenAdded, this, [this](QScreen* screen) {
        watch(screen);
        emit screensChanged();
    });
    connect(qGuiApp, &QGuiApplication::screenRemoved, this, &Displays::screensChanged);
}

void Displays::watch(QScreen* screen) {
    connect(screen, &QScreen::geometryChanged, this, &Displays::screensChanged);
    // Uma mudança só de escala também muda o tamanho que a tela ocupa.
    connect(screen, &QScreen::physicalDotsPerInchChanged, this, &Displays::screensChanged);
}

QVariantList Displays::screens() const {
    QVariantList list;
    for (const QScreen* screen : QGuiApplication::screens()) {
        const NativeDisplay display = nativeDisplay(*screen);
        list << QVariantMap{{QStringLiteral("name"), display.name},
                            {QStringLiteral("model"), screen->model()},
                            {QStringLiteral("virtualX"), display.area.x()},
                            {QStringLiteral("virtualY"), display.area.y()},
                            {QStringLiteral("width"), display.area.width()},
                            {QStringLiteral("height"), display.area.height()}};
    }
    return list;
}
