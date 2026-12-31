// Prévia da webcam lida do dispositivo virtual: a pessoa vê o mesmo que os outros programas.
#include "camera_preview.hpp"

#include <QPainter>

#include "camera_feed.hpp"

CameraPreview::CameraPreview(QQuickItem* parent) : QQuickPaintedItem(parent) {}

CameraPreview::~CameraPreview() {
    stop();
}

void CameraPreview::setNode(const QString& node) {
    if (node == node_) return;
    stop();
    node_ = node;
    if (active_) start();
    emit nodeChanged();
}

void CameraPreview::setActive(bool active) {
    if (active == active_) return;
    active_ = active;
    active ? start() : stop();
    emit activeChanged();
}

void CameraPreview::start() {
    // Sem um nome, o sistema entregaria outra câmera do computador.
    if (node_.isEmpty()) return;
    feed_ = CameraFeed::open(node_, [this](QImage frame) {
        // A pintura pertence à thread da interface.
        QMetaObject::invokeMethod(this, [this, frame = std::move(frame)] {
            if (!active_) return;
            image_ = frame;
            update();
        });
    });
}

void CameraPreview::stop() {
    feed_.reset();
    // A última imagem da pessoa não fica na tela nem na memória.
    image_ = {};
    update();
}

void CameraPreview::paint(QPainter* painter) {
    if (image_.isNull()) return;
    painter->setRenderHint(QPainter::SmoothPixmapTransform);
    // Espelhada como em um espelho comum. Os programas recebem a imagem sem inversão.
    painter->translate(width(), 0);
    painter->scale(-1, 1);
    painter->drawImage(boundingRect(), image_);
}
