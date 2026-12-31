// Desenha o convite no maior tamanho que mantém os quadrados nítidos para a câmera.
#include "qr_code.hpp"

#include <QPainter>
#include <algorithm>
#include <memory>

#include <qrencode.h>

void QrCode::setText(const QString& text) {
    if (text == text_) return;
    text_ = text;
    emit textChanged();
    update();
}

void QrCode::paint(QPainter* painter) {
    if (text_.isEmpty()) return;
    const std::unique_ptr<QRcode, decltype(&QRcode_free)> code(
        QRcode_encodeString8bit(text_.toUtf8().constData(), 0, QR_ECLEVEL_M), QRcode_free);
    if (!code) return;
    // Módulos de tamanho inteiro: bordas borradas dificultam a leitura pela câmera.
    constexpr int kQuiet = 4;
    const int side = static_cast<int>(std::min(width(), height()));
    const int module = std::max(1, side / (code->width + 2 * kQuiet));
    const int used = module * code->width;
    const int left = (static_cast<int>(width()) - used) / 2;
    const int top = (static_cast<int>(height()) - used) / 2;
    painter->fillRect(boundingRect(), Qt::white);
    for (int y = 0; y < code->width; ++y) {
        for (int x = 0; x < code->width; ++x) {
            if ((code->data[y * code->width + x] & 1) == 0) continue;
            painter->fillRect(left + x * module, top + y * module, module, module,
                              QColor(0x07, 0x19, 0x38));
        }
    }
}
