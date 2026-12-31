// Uma thread cuida de todas as portas: procura os aparelhos, troca o modo de quem foi escolhido e
// entrega os canais abertos.
#include "md/usb/usb_host.hpp"

#include <algorithm>
#include <array>
#include <format>
#include <optional>
#include <utility>

#include <libusb.h>

#include "attributes.hpp"
#include "md/core/log.hpp"
#include "md/core/messages.hpp"
#include "md/transport/identity.hpp"

namespace md {
namespace {

constexpr std::uint16_t kGoogle = 0x18d1;
constexpr std::uint8_t kVendorIn = 0x80 | LIBUSB_REQUEST_TYPE_VENDOR;
constexpr std::uint8_t kVendorOut = LIBUSB_REQUEST_TYPE_VENDOR;
constexpr unsigned kControlTimeout = 1'000;
// Trocar de modo faz o aparelho sumir por instantes; mais que isso é cabo retirado.
constexpr Micros kModeChange{4'000'000};
// Um aparelho que aceita o pedido e volta ao modo comum seria reiniciado sem parar.
constexpr int kMaxRequests = 3;
// Um barramento USB não tem mais de sete níveis.
constexpr int kMaxDepth = 7;

// 2D00 a 2D05 são acessórios; 2D02 e 2D03 só têm áudio e não servem.
bool isAccessory(const libusb_device_descriptor& d) {
    return d.idVendor == kGoogle && d.idProduct >= 0x2d00 && d.idProduct <= 0x2d05 &&
           d.idProduct != 0x2d02 && d.idProduct != 0x2d03;
}

std::vector<UsbFace> facesOf(libusb_device* device) {
    libusb_config_descriptor* config = nullptr;
    if (libusb_get_active_config_descriptor(device, &config) != 0) return {};
    std::vector<UsbFace> faces;
    for (int i = 0; i < config->bNumInterfaces; ++i) {
        if (config->interface[i].num_altsetting < 1) continue;
        const libusb_interface_descriptor& face = config->interface[i].altsetting[0];
        faces.push_back({face.bInterfaceClass, face.bInterfaceSubClass, face.bInterfaceProtocol});
    }
    libusb_free_config_descriptor(config);
    return faces;
}

// Um adaptador de rede em uso tem driver no sistema; um celular à espera do pedido, não. Sem acesso
// não dá para saber, e a marca sozinha não justifica incomodar o periférico.
bool inUse(libusb_device* device, std::size_t faces) {
    libusb_device_handle* handle = nullptr;
    if (libusb_open(device, &handle) != 0) return true;
    bool used = false;
    for (std::size_t i = 0; i < faces; ++i) {
        used = used || libusb_kernel_driver_active(handle, static_cast<int>(i)) == 1;
    }
    libusb_close(handle);
    return used;
}

PhoneEvidence evidenceOf(libusb_device* device, std::uint16_t vendor) {
    const std::vector<UsbFace> faces = facesOf(device);
    const PhoneEvidence evidence = phoneEvidence(vendor, faces);
    const bool doubtful = evidence == PhoneEvidence::Maker && inUse(device, faces.size());
    return doubtful ? PhoneEvidence::None : evidence;
}

// O endereço muda cada vez que o aparelho reaparece.
std::pair<int, int> placeOf(libusb_device* device) {
    return {libusb_get_bus_number(device), libusb_get_device_address(device)};
}

// O conector em que o aparelho está, com o nome que o Linux lhe dá: "1-4.2". Esse não muda.
std::string connectorOf(libusb_device* device) {
    std::array<std::uint8_t, kMaxDepth> ports{};
    const int depth = libusb_get_port_numbers(device, ports.data(), static_cast<int>(ports.size()));
    std::string name = std::to_string(libusb_get_bus_number(device));
    for (int i = 0; i < depth; ++i) {
        name += std::format("{}{}", i == 0 ? '-' : '.', ports[static_cast<std::size_t>(i)]);
    }
    return name;
}

// Endereços das duas transferências em bloco do acessório.
struct Endpoints {
    std::uint8_t in = 0;
    std::uint8_t out = 0;
    std::uint16_t packet = 512;
};

// A interface 0 do acessório tem um par de transferências em bloco.
std::optional<Endpoints> accessoryEndpoints(libusb_device* device) {
    libusb_config_descriptor* config = nullptr;
    if (libusb_get_active_config_descriptor(device, &config) != 0) return std::nullopt;
    Endpoints result;
    if (config->bNumInterfaces > 0 && config->interface[0].num_altsetting > 0) {
        const libusb_interface_descriptor& face = config->interface[0].altsetting[0];
        for (int i = 0; i < face.bNumEndpoints; ++i) {
            const libusb_endpoint_descriptor& point = face.endpoint[i];
            if ((point.bmAttributes & LIBUSB_TRANSFER_TYPE_MASK) != LIBUSB_TRANSFER_TYPE_BULK) {
                continue;
            }
            if ((point.bEndpointAddress & LIBUSB_ENDPOINT_IN) != 0) {
                result.in = point.bEndpointAddress;
            } else {
                result.out = point.bEndpointAddress;
                result.packet = std::max<std::uint16_t>(point.wMaxPacketSize, 8);
            }
        }
    }
    libusb_free_config_descriptor(config);
    return result.in != 0 && result.out != 0 ? std::optional(result) : std::nullopt;
}

} // namespace

class UsbHost::Port final : public UsbPort {
  public:
    Port(std::shared_ptr<libusb_context> context, libusb_device_handle* handle, Endpoints endpoints,
         bool accessory)
        : context_(std::move(context)), handle_(handle), endpoints_(endpoints),
          accessory_(accessory) {}
    ~Port() override {
        if (accessory_) {
            libusb_release_interface(handle_, 0);
            libusb_reset_device(handle_);
        }
        libusb_close(handle_);
    }

    int controlIn(std::uint8_t request, std::span<std::uint8_t> data) override {
        return answerOf(libusb_control_transfer(handle_, kVendorIn, request, 0, 0, data.data(),
                                                static_cast<std::uint16_t>(data.size()),
                                                kControlTimeout));
    }
    int controlOut(std::uint8_t request, std::uint16_t index, BytesView data) override {
        // A libusb não altera os dados de saída, apesar da assinatura.
        return answerOf(libusb_control_transfer(
            handle_, kVendorOut, request, 0, index, const_cast<std::uint8_t*>(data.data()),
            static_cast<std::uint16_t>(data.size()), kControlTimeout));
    }
    int bulkIn(std::span<std::uint8_t> data, Millis timeout) override {
        return transfer(endpoints_.in, data.data(), data.size(), timeout);
    }
    int bulkOut(BytesView data, Millis timeout) override {
        return transfer(endpoints_.out, const_cast<std::uint8_t*>(data.data()), data.size(),
                        timeout);
    }
    std::size_t maxPacket() const override { return endpoints_.packet; }

  private:
    // Só a recusa vem do próprio aparelho. O resto pode ser um cabo que se soltou por um instante.
    static int answerOf(int result) {
        if (result >= 0) return result;
        return result == LIBUSB_ERROR_PIPE ? kRefused : kGone;
    }
    int transfer(std::uint8_t endpoint, std::uint8_t* data, std::size_t size, Millis timeout) {
        int moved = 0;
        const int result = libusb_bulk_transfer(handle_, endpoint, data, static_cast<int>(size),
                                                &moved, static_cast<unsigned>(timeout.count()));
        // Um prazo vencido ainda pode ter movido parte dos dados.
        if (result == 0 || result == LIBUSB_ERROR_TIMEOUT || result == LIBUSB_ERROR_INTERRUPTED) {
            return moved;
        }
        return moved > 0 ? moved : kGone;
    }

    const std::shared_ptr<libusb_context> context_;
    libusb_device_handle* handle_;
    const Endpoints endpoints_;
    const bool accessory_;
};

// Da espera pelo aplicativo até o motor largar o canal. Dividido entre quem espera, o canal e a
// thread do cabo.
struct UsbHost::Link {
    std::unique_ptr<UsbChannel> channel; // de quem espera, até `answered` ou `finished`
    std::thread waiter;
    std::atomic<bool> dropped{false};  // ninguém quer mais esperar
    std::atomic<bool> answered{false}; // o aplicativo falou
    std::atomic<bool> finished{false};
    std::atomic<bool> lost{false}; // o cabo se soltou
    bool delivered = false;
    std::mutex mutex;
    UsbHost* owner = nullptr; // nulo depois que o UsbHost termina
};

// A vaga de um aparelho, que continua a mesma enquanto ele some e volta.
struct UsbHost::Slot {
    CableDevice view;
    std::string connector;
    bool present = false;
    bool certain = false; // é um celular, e não só um produto da mesma marca
    Micros seenAt{0};
    Micros armedUntil{0}; // até quando vale o pedido
    bool asked = false;   // o pedido foi de uma pessoa
    // Na opção automática, impede insistir com o mesmo aparelho depois que a pessoa desconectou ou
    // não abriu o aplicativo. Tirar e recolocar o cabo recomeça.
    bool resting = false;
    int requests = 0;            // mudanças de modo já pedidas
    Micros requestedAt{0};       // a última delas
    std::pair<int, int> tried{}; // o endereço que a recebeu, ou o do acessório aberto depois
    std::shared_ptr<Link> link;
};

// Um aparelho visto em uma volta pelas portas.
struct UsbHost::Seen {
    struct Unref {
        void operator()(libusb_device* held) const { libusb_unref_device(held); }
    };
    std::unique_ptr<libusb_device, Unref> device;
    bool accessory = false;
    bool certain = false;
    std::string connector;
    std::string name;
    std::string mark;
    Slot* slot = nullptr;
};

namespace {

// Avisa a thread do cabo quando o motor larga o canal.
class TrackedChannel final : public ByteChannel {
  public:
    TrackedChannel(std::unique_ptr<UsbChannel> inner, std::function<void(bool lost)> ended)
        : inner_(std::move(inner)), ended_(std::move(ended)) {}
    ~TrackedChannel() override {
        const bool lost = inner_->lost();
        inner_.reset();
        ended_(lost);
    }
    std::size_t read(std::span<std::uint8_t> out) override { return inner_->read(out); }
    bool write(BytesView data) override { return inner_->write(data); }
    void setReadDeadline(std::optional<Micros> d) override { inner_->setReadDeadline(d); }
    void close() override { inner_->close(); }
    [[nodiscard]] bool closed() const override { return inner_->closed(); }

  private:
    std::unique_ptr<UsbChannel> inner_;
    const std::function<void(bool)> ended_;
};

Micros now() {
    return SteadyClock::instance().now();
}

} // namespace

UsbHost::UsbHost(Events events, std::string salt)
    : events_(std::move(events)), salt_(std::move(salt)) {
    libusb_context* context = nullptr;
    if (libusb_init(&context) == 0) context_.reset(context, libusb_exit);
    if (context_) thread_ = std::thread([this] { run(); });
}

UsbHost::~UsbHost() {
    if (!context_) return;
    stopping_ = true;
    wake();
    thread_.join();
    libusb_hotplug_deregister_callback(context_.get(), hotplug_);
    for (Slot& slot : slots_) {
        if (!slot.link) continue;
        slot.link->dropped = true;
        if (slot.link->waiter.joinable()) slot.link->waiter.join();
        const std::lock_guard lock(slot.link->mutex);
        slot.link->owner = nullptr;
    }
}

bool UsbHost::available() const {
    return context_ != nullptr;
}

// ---- Pedidos ----

void UsbHost::post(std::function<void()> task) {
    {
        const std::lock_guard lock(tasksMutex_);
        tasks_.push_back(std::move(task));
    }
    wake();
}

void UsbHost::wake() {
    std::atomic_ref<int>(dirty_).store(1);
    if (context_) libusb_interrupt_event_handler(context_.get());
}

UsbHost::Slot* UsbHost::find(const std::string& id) {
    const auto found =
        std::ranges::find_if(slots_, [&](const Slot& slot) { return slot.view.id == id; });
    return found != slots_.end() ? &*found : nullptr;
}

void UsbHost::arm(Slot& slot, bool asked) {
    slot.armedUntil = now() + kArmed;
    slot.asked = asked;
    slot.resting = false;
    slot.requests = 0;
    slot.tried = {};
    if (!slot.link) slot.view.state = CableState::Found;
}

// Espera um novo pedido, ou o cabo sair e voltar.
void UsbHost::rest(Slot& slot) {
    slot.armedUntil = Micros{0};
    slot.asked = false;
    slot.resting = true;
}

void UsbHost::connect(const std::string& id) {
    post([this, id] {
        if (Slot* slot = find(id)) arm(*slot, true);
    });
}

void UsbHost::connectFirst() {
    post([this] { firstUntil_ = now() + kArmed; });
}

void UsbHost::cancel(const std::string& id) {
    post([this, id] {
        Slot* slot = find(id);
        if (slot == nullptr) return;
        rest(*slot);
        if (slot->link) slot->link->dropped = true;
    });
}

void UsbHost::cancelFirst() {
    post([this] { firstUntil_ = Micros{0}; });
}

void UsbHost::recall(std::vector<CableDevice> devices) {
    post([this, devices = std::move(devices)] {
        for (const CableDevice& device : devices) {
            if (Slot* slot = find(device.id)) {
                arm(*slot, false);
            } else if (!device.mark.empty()) {
                returning_[device.mark] = now() + kArmed;
            }
        }
    });
}

void UsbHost::setAutomatic(std::set<std::string> marks) {
    post([this, marks = std::move(marks)]() mutable { automatic_ = std::move(marks); });
}

bool UsbHost::wanted(const Slot& slot) const {
    return now() < slot.armedUntil || (!slot.resting && automatic_.contains(slot.view.mark));
}

// ---- Volta pelas portas ----

void UsbHost::run() {
    const int registered = libusb_hotplug_register_callback(
        context_.get(), LIBUSB_HOTPLUG_EVENT_DEVICE_ARRIVED | LIBUSB_HOTPLUG_EVENT_DEVICE_LEFT, 0,
        LIBUSB_HOTPLUG_MATCH_ANY, LIBUSB_HOTPLUG_MATCH_ANY, LIBUSB_HOTPLUG_MATCH_ANY,
        [](libusb_context*, libusb_device*, libusb_hotplug_event, void* context) {
            std::atomic_ref<int>(static_cast<UsbHost*>(context)->dirty_).store(1);
            return 0;
        },
        this, &hotplug_);
    // Chegar e sair do cabo vira evento, menos onde a libusb não avisa, como no Windows.
    const bool blind = registered != LIBUSB_SUCCESS;
    while (true) {
        // A marca se apaga antes de olhar o que mudou, e o que chegar durante a volta marca de novo.
        // Apagada depois, levaria junto um pedido ainda não visto, que só andaria no evento
        // seguinte.
        const bool dirty = std::atomic_ref<int>(dirty_).exchange(0) != 0;
        if (stopping_) return;
        std::vector<std::function<void()>> tasks;
        {
            const std::lock_guard lock(tasksMutex_);
            tasks.swap(tasks_);
        }
        // O fim de uma conexão vem antes dos pedidos feitos depois dele, para não os apagar.
        settleLinks();
        for (const auto& task : tasks) task();
        if (dirty || blind || unsettled()) scan();
        const bool soon = blind || unsettled();
        timeval timeout{soon ? 0 : 30, soon ? 500'000 : 0};
        // As threads dos canais também atendem à libusb, e uma delas pode gastar o aviso que era
        // para esta. Com a marca em mãos, a libusb a confere de novo antes de dormir.
        libusb_handle_events_timeout_completed(context_.get(), &timeout, &dirty_);
    }
}

// Sem evento que avise, precisam de conferência a troca de modo, que pode não terminar, a permissão
// do sistema, que pode demorar a valer, e o prazo de quem sumiu.
bool UsbHost::unsettled() const {
    return std::ranges::any_of(slots_, [this](const Slot& slot) {
        return !slot.present || (wanted(slot) && (slot.view.state == CableState::Switching ||
                                                  slot.view.state == CableState::NoAccess));
    });
}

std::vector<UsbHost::Seen> UsbHost::look() const {
    std::vector<Seen> seen;
    libusb_device** list = nullptr;
    const auto count = libusb_get_device_list(context_.get(), &list);
    for (ssize_t i = 0; i < count; ++i) {
        libusb_device_descriptor descriptor{};
        if (libusb_get_device_descriptor(list[i], &descriptor) != 0) continue;
        const bool accessory = isAccessory(descriptor);
        const PhoneEvidence evidence =
            accessory ? PhoneEvidence::Certain : evidenceOf(list[i], descriptor.idVendor);
        if (evidence == PhoneEvidence::None) continue;
        std::string connector = connectorOf(list[i]);
        const UsbAttributes known = attributesOf(list[i], connector);
        // Com a libudev 258 a 259.9, quem sai enquanto outro já ocupa a porta continua na lista da
        // libusb. Só um dos dois está no endereço que o sistema dá a ela.
        if (!known.address.empty() &&
            known.address != std::to_string(libusb_get_device_address(list[i]))) {
            continue;
        }
        Seen& found = seen.emplace_back();
        found.device.reset(libusb_ref_device(list[i]));
        found.accessory = accessory;
        found.certain = evidence == PhoneEvidence::Certain;
        found.connector = std::move(connector);
        found.name = msg::sanitizeLabel(known.product);
        if (!known.serial.empty()) {
            const std::string mixed = salt_ + "|" + known.serial;
            const auto digest = sha256(Bytes(mixed.begin(), mixed.end()));
            found.mark = toHex(BytesView(digest).first(8));
        }
    }
    if (count >= 0) libusb_free_device_list(list, 1);
    // Quem já estava no cabo ao abrir o programa aparece sempre na mesma ordem.
    std::ranges::sort(seen, {}, &Seen::connector);
    return seen;
}

// Leva cada aparelho à vaga dele. O conector é a melhor pista; a marca reconhece quem trocou de porta
// ou de velocidade no caminho.
void UsbHost::place(std::vector<Seen>& seen) {
    for (Slot& slot : slots_) slot.present = false;
    const auto match = [&](auto&& same) {
        for (Seen& device : seen) {
            if (device.slot != nullptr) continue;
            const auto found = std::ranges::find_if(
                slots_, [&](const Slot& slot) { return !slot.present && same(slot, device); });
            if (found == slots_.end()) continue;
            found->present = true;
            device.slot = &*found;
        }
    };
    const auto changing = [](const Slot& slot, const Seen& device) {
        return device.accessory && slot.view.state == CableState::Switching;
    };
    match([&](const Slot& slot, const Seen& device) {
        // Alguns aparelhos mudam até o número de série ao trocar de modo.
        const bool same =
            slot.view.mark.empty() || device.mark.empty() || slot.view.mark == device.mark;
        return slot.connector == device.connector && (same || changing(slot, device));
    });
    match([](const Slot& slot, const Seen& device) {
        return !device.mark.empty() && slot.view.mark == device.mark;
    });
    const auto lost = std::ranges::count_if(slots_, [](const Slot& slot) {
        return !slot.present && slot.view.state == CableState::Switching;
    });
    if (lost == 1) match(changing);

    for (Seen& device : seen) {
        if (device.slot == nullptr) {
            device.slot = &slots_.emplace_back();
            device.slot->view.id = std::to_string(++lastId_);
            device.slot->present = true;
        }
        Slot& slot = *device.slot;
        slot.connector = device.connector;
        slot.seenAt = now();
        slot.certain = device.certain;
        // Os que valem são os do modo comum, em que o aparelho chega ao cabo.
        if (slot.view.name.empty()) slot.view.name = device.name;
        if (slot.view.mark.empty()) slot.view.mark = device.mark;
        const auto expected = returning_.extract(slot.view.mark);
        if (!expected.empty() && now() < expected.mapped()) arm(slot, false);
    }
}

void UsbHost::scan() {
    std::vector<Seen> seen = look();
    place(seen);
    // O pedido sem escolha fica com o indício mais forte: um periférico não toma o lugar do celular.
    if (now() < firstUntil_) {
        for (const bool certain : {true, false}) {
            const auto first = std::ranges::find_if(slots_, [&](const Slot& slot) {
                return slot.present && !slot.link && slot.certain == certain &&
                       slot.view.state != CableState::Unsupported;
            });
            if (first == slots_.end()) continue;
            firstUntil_ = Micros{0};
            arm(*first, true);
            break;
        }
    }
    for (const Seen& device : seen) {
        if (!device.slot->link) advance(*device.slot, device);
    }
    // Quem sai do cabo leva a vaga, menos enquanto troca de modo ou se ainda é esperado de volta.
    std::erase_if(slots_, [](const Slot& slot) {
        return !slot.present && !slot.link && now() - slot.seenAt > kModeChange &&
               now() >= slot.armedUntil;
    });
    publish();
}

void UsbHost::publish() {
    std::vector<CableDevice> devices;
    for (const Slot& slot : slots_) {
        // Mudar de modo é sumir por instantes.
        const bool changing =
            slot.view.state == CableState::Switching && now() - slot.requestedAt < kModeChange;
        if (slot.present || changing) devices.push_back(slot.view);
    }
    if (devices == published_) return;
    published_ = std::move(devices);
    events_.changed(published_);
}

void UsbHost::settleLinks() {
    for (Slot& slot : slots_) {
        const std::shared_ptr<Link> link = slot.link;
        if (!link) continue;
        if (link->finished) {
            if (link->waiter.joinable()) link->waiter.join();
            slot.link.reset();
            slot.view.state = CableState::Found;
            // Perdido antes de o aplicativo falar, o pedido espera o aparelho voltar. Pode ter sido só o
            // acessório da sessão anterior, já de saída.
            if (link->lost && !link->delivered && slot.requests < kMaxRequests) continue;
            rest(slot);
            slot.requests = 0;
            slot.tried = {};
            // Um cabo que se soltou volta sem novo pedido.
            if (link->lost && link->delivered) slot.armedUntil = now() + kReplug;
        } else if (link->answered && !link->delivered) {
            link->waiter.join();
            link->delivered = true;
            slot.view.state = CableState::Connected;
            publish();
            const auto ended = [link](bool lost) {
                link->lost = lost;
                link->finished = true;
                const std::lock_guard lock(link->mutex);
                if (link->owner != nullptr) link->owner->wake();
            };
            events_.connected(std::make_unique<TrackedChannel>(std::move(link->channel), ended),
                              slot.view, slot.asked);
        }
    }
}

void UsbHost::advance(Slot& slot, const Seen& seen) {
    if (!wanted(slot)) {
        slot.requests = 0;
        // Um erro continua à vista até alguém pedir de novo.
        if (slot.view.state == CableState::Switching) slot.view.state = CableState::Found;
        return;
    }
    const bool tried = slot.tried == placeOf(seen.device.get());
    if (seen.accessory) {
        // Um acessório que já se perdeu está de saída. O aparelho volta com outro endereço.
        if (!tried) open(slot, seen);
        return;
    }
    if (slot.view.state == CableState::Switching && now() - slot.requestedAt < kModeChange) return;
    // Ou aceitou o pedido e continuou como estava, ou mudou e voltou vezes demais.
    if (tried || slot.requests >= kMaxRequests) {
        rest(slot);
        slot.view.state = CableState::Unsupported;
        return;
    }
    askMode(slot, seen);
}

void UsbHost::askMode(Slot& slot, const Seen& seen) {
    libusb_device_handle* handle = nullptr;
    if (libusb_open(seen.device.get(), &handle) != 0) {
        slot.view.state = CableState::NoAccess;
        return;
    }
    ++slot.requests;
    slot.tried = placeOf(seen.device.get());
    slot.requestedAt = now();
    Port port(context_, handle, {}, false);
    const SwitchResult result = requestAccessory(port);
    if (result == SwitchResult::Unsupported) {
        log::info("cabo", "modo acessório: não aceito");
        slot.view.state = CableState::Unsupported;
        return rest(slot);
    }
    const bool lost = result == SwitchResult::Failed;
    log::info("cabo", "modo acessório: {}", lost ? "pedido perdido no caminho" : "aceito");
    slot.view.state = CableState::Switching;
    if (lost) {
        // Um mau contato não é uma recusa: o pedido se repete já na próxima volta.
        slot.tried = {};
        slot.requestedAt = Micros{0};
    }
    // O prazo recomeça: a pessoa ainda vai abrir o aplicativo e aceitar o acesso.
    if (slot.armedUntil != Micros{0}) slot.armedUntil = now() + kArmed;
}

void UsbHost::open(Slot& slot, const Seen& seen) {
    const auto endpoints = accessoryEndpoints(seen.device.get());
    libusb_device_handle* handle = nullptr;
    // Logo depois de aparecer, a permissão do sistema ainda pode não ter sido aplicada.
    slot.view.state = CableState::NoAccess;
    if (!endpoints || libusb_open(seen.device.get(), &handle) != 0) return;
    if (libusb_claim_interface(handle, 0) != 0) return libusb_close(handle);

    slot.view.state = CableState::WaitingApp;
    slot.tried = placeOf(seen.device.get());
    slot.link = std::make_shared<Link>();
    slot.link->owner = this;
    slot.link->channel =
        std::make_unique<UsbChannel>(std::make_unique<Port>(context_, handle, *endpoints, true));
    // O TLS só começa quando o aplicativo falar; antes disso a pessoa pode estar lendo o pedido de
    // permissão no aparelho. Enquanto isso, os outros aparelhos continuam atendidos.
    slot.link->waiter = std::thread([this, link = slot.link] {
        const Micros limit = now() + kArmed;
        while (!link->dropped && !link->channel->closed() && now() < limit) {
            if (!link->channel->waitData(now())) continue;
            link->answered = true;
            return wake();
        }
        link->lost = link->channel->lost();
        // Sem dono, ele volta ao modo comum.
        link->channel.reset();
        link->finished = true;
        wake();
    });
}

} // namespace md
