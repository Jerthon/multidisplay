// Canal de bytes sobre o descritor do acessório USB. O driver do Android não aceita poll() nem
// acorda com close(): uma thread própria fica presa na leitura e só um sinal a libera.
#pragma once

#include <atomic>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <optional>
#include <thread>

#include <pthread.h>

#include "md/transport/channel.hpp"

namespace md::android {

class AccessoryChannel final : public ByteChannel {
  public:
    // Uma leitura menor que isto descartaria o resto do pacote no driver.
    static constexpr std::size_t kTransfer = 16'384;

    // Assume a posse do descritor.
    explicit AccessoryChannel(int descriptor);
    ~AccessoryChannel() override;

    std::size_t read(std::span<std::uint8_t> out) override;
    bool write(BytesView data) override;
    void setReadDeadline(std::optional<Micros> deadline) override;
    void close() override;
    [[nodiscard]] bool closed() const override { return closed_; }

  private:
    void run();
    bool writeChunk(BytesView chunk);

    const int descriptor_;
    std::atomic<bool> closed_{false};

    mutable std::mutex mutex_;
    std::condition_variable changed_;
    std::deque<Bytes> packets_;
    std::size_t consumed_ = 0; // bytes já entregues do primeiro pacote
    std::optional<Micros> deadline_;
    std::optional<pthread_t> writer_; // thread presa em uma escrita, se houver
    bool finished_ = false;           // a thread de leitura terminou

    std::mutex writing_;
    std::thread reader_;
};

} // namespace md::android
