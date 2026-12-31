// Fila de um roteador em memória: cada pacote sai na vez dele, atrasa como na rede ou se perde.
#include "simulated_network.hpp"

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <deque>
#include <mutex>
#include <optional>
#include <random>
#include <thread>
#include <utility>
#include <vector>

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

// Os dois nomes são impostos pela opção --wrap do ligador.
// NOLINTBEGIN(bugprone-reserved-identifier,cert-dcl37-c,cert-dcl51-cpp)
extern "C" ssize_t __real_sendto(int socket, const void* data, size_t size, int flags,
                                 const sockaddr* to, socklen_t length);
extern "C" ssize_t __wrap_sendto(int socket, const void* data, size_t size, int flags,
                                 const sockaddr* to, socklen_t length);

namespace md::test {
namespace {

// Um roteador comum guarda alguns décimos de segundo antes de começar a jogar fora.
constexpr Micros kRouterQueue{400'000};
// Cabeçalhos de IP, UDP e quadro, que também ocupam a rede.
constexpr std::size_t kOverhead = 28 + 38;

// Direto do sistema, e não do relógio do projeto, que pode já ter sido destruído quando saem os
// últimos pacotes.
Micros currentTime() {
    return std::chrono::duration_cast<Micros>(std::chrono::steady_clock::now().time_since_epoch());
}

class Network {
  public:
    // Nunca é destruída: ao fim do programa, as conexões ainda se despedem por aqui.
    static Network& instance() {
        static Network& network = *new Network;
        return network;
    }
    Network(const Network&) = delete;
    Network& operator=(const Network&) = delete;

    void set(const NetworkConditions& conditions) {
        const std::lock_guard lock(mutex_);
        conditions_ = conditions;
    }
    NetworkUse takeUse() {
        const std::lock_guard lock(mutex_);
        return std::exchange(use_, {});
    }

    // Verdadeiro quando o pacote ficou por conta da rede simulada, entregue mais tarde ou perdido.
    bool take(int socket, const void* data, std::size_t size, const sockaddr* to) {
        if (to == nullptr || to->sa_family != AF_INET) return false;
        const auto address = *reinterpret_cast<const sockaddr_in*>(to);
        const std::lock_guard lock(mutex_);
        if (!conditions_) return false;
        const bool toHost = address.sin_addr.s_addr == hostAddress_;
        Way& way = toHost ? toHost_ : toDevice_;
        const double mbps = toHost ? conditions_->toHostMbps : conditions_->toDeviceMbps;
        const Micros now = currentTime();
        const Micros start = std::max(now, way.freeAt);
        const bool full = start - now > kRouterQueue;
        if (!full) {
            way.freeAt =
                start +
                Micros{static_cast<Micros::rep>(static_cast<double>(size + kOverhead) * 8 / mbps)};
        }
        const bool lost = full || chance_(random_) < conditions_->loss;
        if (!toHost) {
            ++use_.packets;
            use_.bytes += size + kOverhead;
            use_.lost += lost ? 1 : 0;
            use_.longestQueue = std::max(use_.longestQueue, start - now);
        }
        // Como em uma rede de verdade, quem mandou não fica sabendo.
        if (lost) return true;
        const auto jitter =
            std::chrono::duration_cast<Micros>(conditions_->jitter * chance_(random_));
        way.lastDue = std::max(way.lastDue, way.freeAt + conditions_->delay + jitter);
        const auto* bytes = static_cast<const std::byte*>(data);
        // O descritor é copiado porque o original pode fechar antes de o pacote sair, e o número
        // dele passaria a ser de outra conexão.
        way.packets.push_back({fcntl(socket, F_DUPFD_CLOEXEC, 0), address, way.lastDue,
                               std::vector<std::byte>(bytes, bytes + size)});
        wake_.notify_all();
        return true;
    }

  private:
    struct Packet {
        int socket = -1;
        sockaddr_in to{};
        Micros due{0};
        std::vector<std::byte> data;
    };
    // Um sentido: quando o último pacote termina de passar e o que ainda está no caminho.
    struct Way {
        Micros freeAt{0};
        Micros lastDue{0};
        std::deque<Packet> packets;
    };

    Network() : carrier_([this] { carry(); }) {}

    [[noreturn]] void carry() {
        std::unique_lock lock(mutex_);
        while (true) {
            Way* next = nullptr;
            for (Way* way : {&toDevice_, &toHost_}) {
                if (way->packets.empty()) continue;
                if (next == nullptr || way->packets.front().due < next->packets.front().due)
                    next = way;
            }
            if (next == nullptr) {
                wake_.wait(lock);
                continue;
            }
            const Micros early = next->packets.front().due - currentTime();
            if (early > Micros{0}) {
                wake_.wait_for(lock, early);
                continue;
            }
            const Packet packet = std::move(next->packets.front());
            next->packets.pop_front();
            lock.unlock();
            (void)__real_sendto(packet.socket, packet.data.data(), packet.data.size(), 0,
                                reinterpret_cast<const sockaddr*>(&packet.to), sizeof packet.to);
            ::close(packet.socket);
            lock.lock();
        }
    }

    const in_addr_t hostAddress_ = ::inet_addr(kHostAddress);
    std::mutex mutex_;
    std::condition_variable wake_;
    std::optional<NetworkConditions> conditions_;
    Way toDevice_;
    Way toHost_;
    NetworkUse use_;
    std::minstd_rand random_{8}; // semente fixa: cada ensaio perde os mesmos pacotes
    std::uniform_real_distribution<double> chance_{0.0, 1.0};
    std::thread carrier_;
};

} // namespace

void setNetwork(const NetworkConditions& conditions) {
    Network::instance().set(conditions);
}

NetworkUse takeNetworkUse() {
    return Network::instance().takeUse();
}

} // namespace md::test

extern "C" ssize_t __wrap_sendto(int socket, const void* data, size_t size, int flags,
                                 const sockaddr* to, socklen_t length) {
    if (md::test::Network::instance().take(socket, data, size, to))
        return static_cast<ssize_t>(size);
    return __real_sendto(socket, data, size, flags, to, length);
}
// NOLINTEND(bugprone-reserved-identifier,cert-dcl37-c,cert-dcl51-cpp)
