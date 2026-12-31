#include "accessory_channel.hpp"

#include <algorithm>
#include <cerrno>
#include <csignal>
#include <utility>

#include <unistd.h>

namespace md::android {
namespace {

// Um megabyte à espera do TLS. Além disso, a leitura para e o cabo segura o computador.
constexpr std::size_t kMaxPackets = 64;
// Um pacote cheio não encerra a transferência no computador, que ficaria esperando o resto.
constexpr std::size_t kUsbPacket = 512;
constexpr Millis kKickInterval{10};
// Ignorado por padrão e sem uso pelo Android; serve só para interromper chamadas presas.
constexpr int kWakeSignal = SIGURG;

void installWakeSignal() {
    static const bool installed = [] {
        struct sigaction action{};
        action.sa_handler = [](int) {};
        // Sem SA_RESTART de propósito: a chamada interrompida precisa retornar.
        return sigaction(kWakeSignal, &action, nullptr) == 0;
    }();
    (void)installed;
}

} // namespace

AccessoryChannel::AccessoryChannel(int descriptor) : descriptor_(descriptor) {
    installWakeSignal();
    // A thread pode encerrar o canal antes mesmo de o construtor terminar.
    const std::lock_guard lock(mutex_);
    reader_ = std::thread([this] { run(); });
}

AccessoryChannel::~AccessoryChannel() {
    close();
    std::unique_lock lock(mutex_);
    // Um sinal enviado logo antes da leitura se perderia; repete até a thread sair.
    while (!changed_.wait_for(lock, kKickInterval, [this] { return finished_; })) {
        pthread_kill(reader_.native_handle(), kWakeSignal);
    }
    lock.unlock();
    reader_.join();
    ::close(descriptor_);
}

void AccessoryChannel::run() {
    Bytes buffer(kTransfer);
    while (!closed_) {
        const ssize_t size = ::read(descriptor_, buffer.data(), buffer.size());
        if (size > 0) {
            std::unique_lock lock(mutex_);
            changed_.wait(lock, [this] { return closed_ || packets_.size() < kMaxPackets; });
            packets_.emplace_back(buffer.begin(), buffer.begin() + size);
            changed_.notify_all();
        } else if (size == 0 || errno != EINTR) {
            close(); // cabo retirado
        }
    }
    std::unique_lock lock(mutex_);
    // Solta também quem estiver preso na escrita. A trava garante que a thread ainda existe.
    while (writer_) {
        pthread_kill(*writer_, kWakeSignal);
        changed_.wait_for(lock, kKickInterval);
    }
    finished_ = true;
    changed_.notify_all();
}

std::size_t AccessoryChannel::read(std::span<std::uint8_t> out) {
    std::unique_lock lock(mutex_);
    while (packets_.empty()) {
        if (closed_) return 0;
        if (!deadline_) {
            changed_.wait(lock);
            continue;
        }
        const Micros left = *deadline_ - SteadyClock::instance().now();
        if (left <= Micros{0}) return 0;
        changed_.wait_for(lock, left);
    }
    const Bytes& packet = packets_.front();
    const std::size_t size = std::min(out.size(), packet.size() - consumed_);
    std::copy_n(packet.begin() + static_cast<std::ptrdiff_t>(consumed_), size, out.begin());
    consumed_ += size;
    if (consumed_ == packet.size()) {
        packets_.pop_front();
        consumed_ = 0;
        changed_.notify_all();
    }
    return size;
}

bool AccessoryChannel::write(BytesView data) {
    const std::lock_guard writing(writing_);
    while (!data.empty()) {
        std::size_t size = std::min(data.size(), kTransfer);
        if (size > 1 && size % kUsbPacket == 0) --size;
        if (!writeChunk(data.first(size))) return false;
        data = data.subspan(size);
    }
    return true;
}

// Anota a thread que escreve. Só um sinal interrompe uma escrita presa, e close() depende disso.
bool AccessoryChannel::writeChunk(BytesView chunk) {
    while (!chunk.empty()) {
        {
            const std::lock_guard lock(mutex_);
            if (closed_) return false;
            writer_ = pthread_self();
        }
        const ssize_t size = ::write(descriptor_, chunk.data(), chunk.size());
        const int error = errno;
        {
            const std::lock_guard lock(mutex_);
            writer_.reset();
        }
        changed_.notify_all();
        if (size > 0) {
            chunk = chunk.subspan(static_cast<std::size_t>(size));
        } else if (error != EINTR) {
            close();
            return false;
        }
    }
    return true;
}

void AccessoryChannel::setReadDeadline(std::optional<Micros> deadline) {
    {
        const std::lock_guard lock(mutex_);
        deadline_ = deadline;
    }
    changed_.notify_all();
}

void AccessoryChannel::close() {
    if (closed_.exchange(true)) return;
    {
        // Sem a trava, quem está entre a checagem e a espera perderia o aviso.
        const std::lock_guard lock(mutex_);
        if (!finished_) pthread_kill(reader_.native_handle(), kWakeSignal);
    }
    changed_.notify_all();
}

} // namespace md::android
