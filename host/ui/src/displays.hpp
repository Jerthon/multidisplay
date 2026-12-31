// As telas ligadas a este computador, com os nomes e as coordenadas que o agente usa.
#pragma once

#include <QObject>
#include <QRectF>
#include <QString>
#include <QVariantList>

#include <qqmlregistration.h>

class QScreen;

class Displays final : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
    // Cada uma: { name, model, virtualX, virtualY, width, height }.
    Q_PROPERTY(QVariantList screens READ screens NOTIFY screensChanged)

  public:
    explicit Displays(QObject* parent = nullptr);
    [[nodiscard]] QVariantList screens() const;

  signals:
    void screensChanged();

  private:
    void watch(QScreen* screen);
};

// A mesma tela, vista pelo Qt e pelo agente. Cada sistema sabe ligar uma à outra.
struct NativeDisplay {
    QString name;
    QRectF area;
};
[[nodiscard]] NativeDisplay nativeDisplay(const QScreen& screen);
