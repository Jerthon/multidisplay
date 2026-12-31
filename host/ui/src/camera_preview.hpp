// Prévia local da câmera virtual, lida como qualquer programa a leria. Nada é gravado.
#pragma once

#include <QImage>
#include <QQuickPaintedItem>
#include <QString>
#include <memory>

#include <qqmlregistration.h>

class CameraFeed;

class CameraPreview : public QQuickPaintedItem {
    Q_OBJECT
    QML_ELEMENT
    // Como o sistema chama a câmera. Cada aparelho tem a sua.
    Q_PROPERTY(QString node MEMBER node_ WRITE setNode NOTIFY nodeChanged)
    Q_PROPERTY(bool active MEMBER active_ WRITE setActive NOTIFY activeChanged)

  public:
    explicit CameraPreview(QQuickItem* parent = nullptr);
    ~CameraPreview() override;
    void setNode(const QString& node);
    void setActive(bool active);
    void paint(QPainter* painter) override;

  signals:
    void nodeChanged();
    void activeChanged();

  private:
    void start();
    void stop();

    QString node_;
    bool active_ = false;
    std::unique_ptr<CameraFeed> feed_;
    QImage image_;
};
