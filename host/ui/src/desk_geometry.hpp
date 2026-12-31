// A conta do encaixe para o QML. Os lugares são mapas com os mesmos nomes do canal do agente (side,
// align, shift, neighbor), e os monitores, com nome e área.
#pragma once

#include <QObject>
#include <QRectF>
#include <QSizeF>
#include <QVariantList>
#include <QVariantMap>

#include <qqmlregistration.h>

class DeskGeometry final : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

  public:
    explicit DeskGeometry(QObject* parent = nullptr) : QObject(parent) {}

    Q_INVOKABLE [[nodiscard]] static QRectF areaAt(const QVariantMap& spot, QSizeF size,
                                                   const QVariantList& monitors);
    // Vazio quando a área não encosta em nenhum monitor.
    Q_INVOKABLE [[nodiscard]] static QVariantMap spotOf(const QRectF& area,
                                                        const QVariantList& monitors);
    Q_INVOKABLE [[nodiscard]] static QVariantMap
    nearest(const QRectF& dragged, const QVariantList& monitors, double magnet);
    // `direction` usa os nomes dos lados.
    Q_INVOKABLE [[nodiscard]] static QVariantMap next(const QVariantMap& from, QSizeF size,
                                                      const QVariantList& monitors,
                                                      const QString& direction);
};
