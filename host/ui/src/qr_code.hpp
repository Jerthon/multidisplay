// QR Code desenhado localmente. O conteúdo é um segredo de uso único e não sai deste processo.
#pragma once

#include <QQuickPaintedItem>

#include <qqmlregistration.h>

class QrCode : public QQuickPaintedItem {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QString text MEMBER text_ WRITE setText NOTIFY textChanged)

  public:
    explicit QrCode(QQuickItem* parent = nullptr) : QQuickPaintedItem(parent) {}
    void setText(const QString& text);
    void paint(QPainter* painter) override;

  signals:
    void textChanged();

  private:
    QString text_;
};
