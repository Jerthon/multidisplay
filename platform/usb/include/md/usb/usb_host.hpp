// Acompanha os aparelhos Android no cabo, pede o modo acessório a quem a pessoa escolher e entrega o
// canal de cada um.
#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <list>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "md/usb/accessory.hpp"

struct libusb_context;

namespace md {

// Situação de um aparelho no cabo, como a interface a mostra.
enum class CableState : std::uint8_t {
    Found,      // aguarda a decisão da pessoa
    Switching,  // pedido enviado; o aparelho está mudando de modo
    WaitingApp, // falta abrir o MultiDisplay ou aceitar a permissão no aparelho
    Connected,
    NoAccess,    // o sistema negou o acesso ao aparelho
    Unsupported, // o aparelho não aceita o modo acessório
};
[[nodiscard]] std::string_view toString(CableState state);

// Um aparelho Android no cabo. Nada aqui prova quem ele é: isso cabe ao TLS.
struct CableDevice {
    std::string id;   // vale enquanto ele estiver no cabo, inclusive ao mudar de modo
    std::string name; // como o fabricante o chama; pode vir vazio
    std::string mark; // a mesma sempre que este aparelho volta; vazia quando ele não se identifica
    CableState state = CableState::Found;
    friend bool operator==(const CableDevice&, const CableDevice&) = default;
};

class UsbHost {
  public:
    // Tempo para plugar o cabo ou aceitar a permissão depois de pedir a conexão.
    static constexpr Micros kArmed{60'000'000};
    // Prazo para recolocar um cabo que se soltou durante a sessão.
    static constexpr Micros kReplug{15'000'000};

    // Chamados na thread do cabo.
    struct Events {
        // `asked` diz que alguém pediu esta conexão no computador.
        std::function<void(std::unique_ptr<ByteChannel>, const CableDevice&, bool asked)> connected;
        std::function<void(const std::vector<CableDevice>&)> changed;
    };

    // O número de série de um aparelho só sai daqui misturado ao `salt`, para que a marca não o
    // identifique em nenhum outro lugar.
    UsbHost(Events events, std::string salt);
    ~UsbHost();
    UsbHost(const UsbHost&) = delete;
    UsbHost& operator=(const UsbHost&) = delete;

    // Falso quando a libusb não iniciou.
    [[nodiscard]] bool available() const;

    // Pedido da pessoa. Nenhum aparelho muda de modo sem ele, salvo na opção automática.
    void connect(const std::string& id);
    void connectFirst(); // o primeiro que houver ou aparecer
    void cancel(const std::string& id);
    void cancelFirst();
    // Chama de volta quem já estava conectado, inclusive quem o cabo perde por instantes, como ao
    // acordar o computador.
    void recall(std::vector<CableDevice> devices);
    // Aparelhos que se conectam sozinhos ao aparecer.
    void setAutomatic(std::set<std::string> marks);

  private:
    class Port;
    struct Link;
    struct Slot;
    struct Seen;

    void post(std::function<void()> task);
    void run();
    void scan();
    void settleLinks();
    [[nodiscard]] std::vector<Seen> look() const;
    void place(std::vector<Seen>& seen);
    void advance(Slot& slot, const Seen& seen);
    void open(Slot& slot, const Seen& seen);
    void askMode(Slot& slot, const Seen& seen);
    void arm(Slot& slot, bool asked);
    static void rest(Slot& slot);
    [[nodiscard]] Slot* find(const std::string& id);
    [[nodiscard]] bool wanted(const Slot& slot) const;
    [[nodiscard]] bool unsettled() const;
    void publish();
    void wake();

    const Events events_;
    const std::string salt_;
    // Cada aparelho aberto também a segura, porque um canal pode terminar depois deste objeto.
    std::shared_ptr<libusb_context> context_;
    int hotplug_ = 0;
    // Algo mudou desde a última volta. É um inteiro comum porque a libusb também o lê.
    alignas(std::atomic_ref<int>::required_alignment) int dirty_ = 1;
    std::atomic<bool> stopping_{false};
    std::mutex tasksMutex_;
    std::vector<std::function<void()>> tasks_;

    // Só a thread do cabo usa o que vem abaixo.
    std::list<Slot> slots_;
    std::vector<CableDevice> published_;
    std::set<std::string> automatic_;
    std::map<std::string, Micros> returning_; // marcas esperadas de volta, e até quando
    Micros firstUntil_{0};
    int lastId_ = 0;
    std::thread thread_;
};

} // namespace md
