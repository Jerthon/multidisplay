// Transmite a imagem da câmera a quem a estiver mostrando, sem esperar pelos lentos.
#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "md/core/bytes.hpp"
#include "md/media/pixels.hpp"
#include "md/windows/pipe_server.hpp"

namespace md::win {

class CameraFeed {
  public:
    // Nulo quando o nome já é de outro programa.
    [[nodiscard]] static std::unique_ptr<CameraFeed> open(const std::wstring& name);
    ~CameraFeed();
    CameraFeed(const CameraFeed&) = delete;
    CameraFeed& operator=(const CameraFeed&) = delete;

    // `draw` preenche o próximo quadro, e quem ainda mostrava os anteriores os perde.
    void show(const std::function<void(const pixels::Nv12& image)>& draw);
    [[nodiscard]] bool watched() const { return watchers_ > 0; }

  private:
    explicit CameraFeed(const std::wstring& name);
    void attend(HANDLE pipe);

    const Handle stop_ = newEvent();
    std::atomic<int> watchers_{0};
    std::mutex drawing_;
    std::mutex mutex_;
    std::condition_variable wake_;
    // Reaproveitados quando ninguém mais os lê. Cada leitor segura no máximo um.
    std::vector<std::shared_ptr<Bytes>> frames_;
    std::shared_ptr<Bytes> latest_;
    std::uint64_t version_ = 0;
    bool stopping_ = false;
    PipeServer pipe_; // as threads dele usam os anteriores
    std::thread thread_;
};

} // namespace md::win
