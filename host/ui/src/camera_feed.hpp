// De onde vêm as imagens da câmera virtual. Cada sistema a oferece de um jeito.
#pragma once

#include <QImage>
#include <QString>
#include <functional>
#include <memory>

class CameraFeed {
  public:
    using Show = std::function<void(QImage frame)>; // em uma thread do sistema

    // `node` é como o sistema chama a câmera. Nulo quando ela não pode ser aberta.
    [[nodiscard]] static std::unique_ptr<CameraFeed> open(const QString& node, Show show);
    ~CameraFeed(); // depois disto, `show` não é mais chamado
    CameraFeed(const CameraFeed&) = delete;
    CameraFeed& operator=(const CameraFeed&) = delete;

  private:
    struct Impl;
    explicit CameraFeed(std::unique_ptr<Impl> impl);
    const std::unique_ptr<Impl> impl_;
};
