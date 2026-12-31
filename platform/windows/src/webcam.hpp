// A câmera de um aparelho neste computador: decodifica o vídeo dela e o mostra como webcam.
#pragma once

#include <atomic>
#include <memory>
#include <mutex>
#include <string>

#include "camera_feed.hpp"
#include "h264_decoder.hpp"
#include "md/core/executor.hpp"
#include "md/host/platform.hpp"
#include "virtual_camera.hpp"

namespace md::win {

class Webcam final : public CameraOutput {
  public:
    // `pipe` é o nome por onde `feed` manda a imagem.
    Webcam(std::unique_ptr<CameraFeed> feed, std::string label, std::wstring pipe, VideoCodec codec,
           Events events);
    ~Webcam() override;

    void setOpen(bool open) override;
    void setRotation(Rotation rotation) override { rotation_ = rotation; }
    void push(BytesView annexB) override;
    [[nodiscard]] bool inUse() const override { return feed_->watched(); }

  private:
    // Põe a câmera na lista do Windows, se ainda não estiver.
    void enlist();
    void fail();

    const std::string label_;
    const std::wstring pipe_;
    const VideoCodec codec_;
    const Events events_;
    std::atomic<Rotation> rotation_{Rotation::None};
    std::atomic<bool> open_{false};
    std::atomic<bool> leaving_{false};
    std::atomic<bool> broken_{false}; // já avisado desde a última abertura
    const std::unique_ptr<CameraFeed> feed_;
    std::mutex mutex_;
    std::unique_ptr<H264Decoder> decoder_;
    std::unique_ptr<VirtualCamera> camera_; // só na thread abaixo
    // O Windows leva até alguns segundos para acrescentar ou tirar uma câmera. Último membro: suas tarefas
    // usam os outros.
    ThreadExecutor system_{"câmera"};
};

} // namespace md::win
