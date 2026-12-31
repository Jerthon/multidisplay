// Do cabo ligado ao canal aberto, com um celular simulado no barramento. A libusb é a verdadeira:
// só o sistema embaixo dela é de mentira, feito pelo umockdev.
#include <algorithm>
#include <cerrno>
#include <cstddef>
#include <cstring>
#include <deque>
#include <format>
#include <list>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include <gtest/gtest.h>
#include <linux/usbdevice_fs.h>
#include <sys/ioctl.h>
#include <umockdev.h>

#include "md/transport/identity.hpp"
#include "md/usb/usb_host.hpp"
#include "observed.hpp"

using namespace md;
using namespace md::test;

namespace {

constexpr std::uint8_t kIn = 0x81;
constexpr std::uint8_t kOut = 0x01;

// Um periférico como o sistema o vê.
struct Gadget {
    std::uint16_t vendor = 0x18d1;
    std::uint16_t product = 0x4ee1;
    UsbFace face{0x06, 0x01, 0x01};
    bool supported = true; // aceita o modo acessório
    bool driven = false;   // um driver do sistema já o usa
    int stumbles = 0;      // pedidos perdidos no caminho, como em um mau contato
    bool broken = false;   // nenhuma leitura chega ao fim
};
const Gadget kPhone;
const Gadget kOldPhone{0x04e8, 0x6860, {0x06, 0x01, 0x01}, false};
const Gadget kAccessory{0x18d1, 0x2d00, {0xff, 0xff, 0x00}};
// Adaptador de Wi-Fi com a mesma marca de alguns celulares.
const Gadget kAdapter{0x0e8d, 0x7612, {0xff, 0xff, 0xff}, false, true};
const Gadget kRootHub{0x1d6b, 0x0002, {0x09, 0x00, 0x00}, false, true};

// Descritores que o aparelho enviaria: dispositivo, configuração, interface e um par de
// transferências em bloco.
std::string descriptors(const Gadget& gadget) {
    const auto low = [](int value) { return static_cast<std::uint8_t>(value & 0xff); };
    const auto high = [](int value) { return static_cast<std::uint8_t>(value >> 8); };
    return toHex(Bytes{18, 1, 0x00, 0x02, 0, 0, 0, 64, low(gadget.vendor), high(gadget.vendor),
                       low(gadget.product), high(gadget.product), 0, 1, 0, 0, 0, 1}) +
           toHex(Bytes{9, 2, 32, 0, 1, 1, 0, 0x80, 250}) +
           toHex(Bytes{9, 4, 0, 0, 2, gadget.face.kind, gadget.face.subkind, gadget.face.protocol,
                       0}) +
           toHex(Bytes{7, 5, kIn, 2, 0x00, 0x02, 0}) + toHex(Bytes{7, 5, kOut, 2, 0x00, 0x02, 0});
}

struct Unref {
    void operator()(gpointer object) const { g_object_unref(object); }
};
using Data = std::unique_ptr<UMockdevIoctlData, Unref>;

// Um aparelho ligado. Responde, na thread do umockdev, ao que a libusb pede ao sistema.
class Device : public Observed {
  public:
    explicit Device(const Gadget& gadget)
        : gadget_(gadget), handler_(umockdev_ioctl_base_new()), stumbles_(gadget.stumbles) {
        g_signal_connect(handler_.get(), "handle-ioctl", G_CALLBACK(onIoctl), this);
    }

    [[nodiscard]] UMockdevIoctlBase* handler() const { return handler_.get(); }
    void vanish() {
        change([&] { gone_ = true; });
    }
    // O aplicativo do aparelho fala pelo cabo.
    void say(const Bytes& data) {
        change([&] { outgoing_.push_back(data); });
    }

    // Só sob a trava: dentro de wait() ou read().
    std::vector<std::string> identity;
    int requests = 0;
    bool started = false;
    bool claimed = false; // o computador o abriu para conversar
    int resets = 0;
    Bytes heard;

  private:
    struct Transfer {
        Data urb;
        Data buffer;
        bool finished = false;
        [[nodiscard]] usbdevfs_urb& info() const {
            return *reinterpret_cast<usbdevfs_urb*>(urb->data);
        }
    };

    static gboolean onIoctl(UMockdevIoctlBase* /*handler*/, UMockdevIoctlClient* client,
                            gpointer self) {
        static_cast<Device*>(self)->answer(client);
        return TRUE;
    }

    void answer(UMockdevIoctlClient* client) {
        UMockdevIoctlData* argument = umockdev_ioctl_client_get_arg(client);
        int error = 0;
        const gulong request = umockdev_ioctl_client_get_request(client);
        change([&] {
            if (gone_ && request != USBDEVFS_REAPURBNDELAY) {
                error = ENODEV;
            } else {
                error = handle(request, argument);
            }
        });
        // A libusb pergunta sem parar enquanto espera; uma pausa poupa o processador.
        if (error == EAGAIN) std::this_thread::sleep_for(Millis{1});
        umockdev_ioctl_client_complete(client, error == 0 ? 0 : -1, error);
    }

    // Devolve o erro que o sistema daria, ou zero.
    int handle(gulong request, UMockdevIoctlData* argument) {
        const auto resolve = [&](std::size_t size) {
            return Data(umockdev_ioctl_data_resolve(argument, 0, size, nullptr));
        };
        switch (request) {
        case USBDEVFS_GET_CAPABILITIES: {
            const Data flags = resolve(sizeof(std::uint32_t));
            std::memset(flags->data, 0, sizeof(std::uint32_t));
            return 0;
        }
        case USBDEVFS_GETDRIVER: {
            if (!gadget_.driven) return ENODATA;
            const Data name = resolve(sizeof(usbdevfs_getdriver));
            std::strcpy(reinterpret_cast<usbdevfs_getdriver*>(name->data)->driver, "mt76x2u");
            return 0;
        }
        case USBDEVFS_CLAIMINTERFACE: claimed = true; return 0;
        case USBDEVFS_RELEASEINTERFACE: return 0;
        case USBDEVFS_RESET: ++resets; return 0;
        case USBDEVFS_SUBMITURB: submit(resolve(sizeof(usbdevfs_urb))); return 0;
        case USBDEVFS_REAPURBNDELAY: return reap(resolve(sizeof(gpointer)).get());
        case USBDEVFS_DISCARDURB: return discard(*reinterpret_cast<gulong*>(argument->data));
        default: return ENOTTY;
        }
    }

    void submit(Data urb) {
        const auto size =
            static_cast<std::size_t>(reinterpret_cast<usbdevfs_urb*>(urb->data)->buffer_length);
        Data buffer(
            umockdev_ioctl_data_resolve(urb.get(), offsetof(usbdevfs_urb, buffer), size, nullptr));
        Transfer transfer{std::move(urb), std::move(buffer)};
        usbdevfs_urb& info = transfer.info();
        if (info.type == USBDEVFS_URB_TYPE_CONTROL) {
            control(info, transfer.buffer->data);
            transfer.finished = true;
        } else if (info.endpoint == kOut) {
            heard.insert(heard.end(), transfer.buffer->data, transfer.buffer->data + size);
            finish(info, 0, static_cast<int>(size));
            transfer.finished = true;
        }
        flying_.push_back(std::move(transfer));
    }

    // Pedidos do modo acessório, como o Android os atende.
    void control(usbdevfs_urb& info, std::uint8_t* packet) {
        ++requests;
        if (stumbles_ > 0) {
            --stumbles_;
            return finish(info, -EPROTO, 0);
        }
        const int size = info.buffer_length - 8;
        const std::uint8_t request = packet[1];
        if (!gadget_.supported || packet[0] != (request == 51 ? 0xc0 : 0x40)) {
            return finish(info, -EPIPE, 0);
        }
        if (request == 51) {
            packet[8] = 2;
            packet[9] = 0;
        } else if (request == 52) {
            EXPECT_EQ(packet[4], identity.size());
            identity.emplace_back(reinterpret_cast<const char*>(packet + 8));
        } else if (request == 53) {
            started = true;
        }
        finish(info, 0, size);
    }

    static void finish(usbdevfs_urb& info, int status, int moved) {
        info.status = status;
        info.actual_length = moved;
    }

    // Entrega à libusb uma transferência concluída.
    int reap(UMockdevIoctlData* slot) {
        for (auto it = flying_.begin(); it != flying_.end(); ++it) {
            if (!it->finished && (gone_ || gadget_.broken)) {
                finish(it->info(), -ESHUTDOWN, 0);
            } else if (!it->finished) {
                if (outgoing_.empty()) continue;
                const Bytes packet = std::move(outgoing_.front());
                outgoing_.pop_front();
                std::ranges::copy(packet, it->buffer->data);
                finish(it->info(), 0, static_cast<int>(packet.size()));
            }
            umockdev_ioctl_data_set_ptr(slot, 0, it->urb.get());
            flying_.erase(it);
            return 0;
        }
        return gone_ ? ENODEV : EAGAIN;
    }

    int discard(gulong address) {
        const auto found = std::ranges::find_if(
            flying_, [&](const Transfer& t) { return t.urb->client_addr == address; });
        if (found == flying_.end() || found->finished) return EINVAL;
        finish(found->info(), -ENOENT, 0);
        found->finished = true;
        return 0;
    }

    const Gadget gadget_;
    const std::unique_ptr<UMockdevIoctlBase, Unref> handler_;
    int stumbles_;
    std::list<Transfer> flying_;
    std::deque<Bytes> outgoing_;
    bool gone_ = false;
};

// Onde e como um aparelho aparece. A porta zero é qualquer uma ainda não usada.
struct Plug {
    int port = 0;
    std::string serial{};
    std::string product{};
};

// O barramento. Ligar e desligar avisa a libusb, como o sistema faria.
class Bus {
  public:
    Bus() : testbed_(umockdev_testbed_new()) { plug(kRootHub); }

    Device& plug(const Gadget& gadget, const Plug& how = {}) {
        const int address = static_cast<int>(slots_.size()) + 1;
        const int port = how.port != 0 ? how.port : 100 + address;
        const std::string node = std::format("/dev/bus/usb/001/{:03}", address);
        Slot& slot = slots_.emplace_back(address == 1 ? "/devices/usb1"
                                                      : std::format("/devices/usb1/1-{}", port),
                                         port, std::make_unique<Device>(gadget));
        std::string text = std::format(
            "P: {}\nN: {}\nE: SUBSYSTEM=usb\nE: DEVTYPE=usb_device\nE: DEVNAME={}\nE: BUSNUM=001\n"
            "E: DEVNUM={:03}\nA: busnum=1\\n\nA: devnum={}\\n\nA: bConfigurationValue=1\\n\n"
            "A: speed=480\\n\nH: descriptors={}\n",
            slot.path, node.substr(5), node, address, address, descriptors(gadget));
        if (!how.serial.empty()) text += std::format("A: serial={}\\n\n", how.serial);
        if (!how.product.empty()) text += std::format("A: product={}\\n\n", how.product);
        // Quem responde vem antes do aparelho: a libusb o abre assim que ele aparece.
        EXPECT_TRUE(umockdev_testbed_attach_ioctl(testbed_.get(), node.c_str(),
                                                  slot.device->handler(), nullptr));
        EXPECT_TRUE(umockdev_testbed_add_from_string(testbed_.get(), text.c_str(), nullptr));
        return *slot.device;
    }
    // Outro aparelho ocupa a porta, e a libusb só fica sabendo da chegada dele.
    void replace(Device& device, const std::string& serial) {
        const std::string path = "/sys" + slotOf(device)->path;
        const std::string address = std::to_string(slots_.size() + 1);
        umockdev_testbed_set_attribute(testbed_.get(), path.c_str(), "devnum", address.c_str());
        umockdev_testbed_set_attribute(testbed_.get(), path.c_str(), "serial", serial.c_str());
        umockdev_testbed_uevent(testbed_.get(), path.c_str(), "add");
    }
    // Devolve a porta que ficou livre.
    int unplug(Device& device) {
        const auto slot = slotOf(device);
        device.vanish();
        umockdev_testbed_remove_device(testbed_.get(), ("/sys" + slot->path).c_str());
        return slot->port;
    }

  private:
    struct Slot {
        std::string path;
        int port;
        std::unique_ptr<Device> device; // continua existindo depois de desligado
    };
    [[nodiscard]] std::list<Slot>::iterator slotOf(const Device& device) {
        return std::ranges::find_if(
            slots_, [&](const Slot& candidate) { return candidate.device.get() == &device; });
    }
    const std::unique_ptr<UMockdevTestbed, Unref> testbed_;
    std::list<Slot> slots_;
};

class UsbHostTest : public testing::Test {
  protected:
    struct Opened {
        std::unique_ptr<ByteChannel> channel;
        bool asked = false;
    };

    void start() {
        UsbHost::Events events;
        events.connected = [this](std::unique_ptr<ByteChannel> channel, const CableDevice& device,
                                  bool asked) {
            seen.change([&] { opened[device.id] = {std::move(channel), asked}; });
        };
        events.changed = [this](const std::vector<CableDevice>& now) {
            seen.change([&] { devices = now; });
        };
        host = std::make_unique<UsbHost>(std::move(events), "sal");
        ASSERT_TRUE(host->available());
    }
    ~UsbHostTest() override {
        opened.clear();
        host.reset();
    }

    // O aparelho que está há mais tempo no cabo.
    bool becomes(CableState wanted) {
        return seen.wait([&] { return !devices.empty() && devices.front().state == wanted; });
    }
    [[nodiscard]] std::string idOf(std::size_t index = 0) {
        return seen.read([&] { return devices.at(index).id; });
    }
    void connect(std::size_t index = 0) {
        ASSERT_TRUE(seen.wait([&] { return devices.size() > index; }));
        host->connect(idOf(index));
    }
    static bool asked(Device& device) {
        return device.wait([&] { return device.started; });
    }
    // Certifica-se de que nada acontece por um tempo.
    static bool leftAlone(Device& device, Millis time) {
        return !device.wait([&] { return device.requests > 0; }, time);
    }
    // O aparelho obedece: some e volta na mesma porta, com a outra identidade.
    Device& changeMode(Device& phone, Plug how = {}) {
        EXPECT_TRUE(asked(phone));
        const int port = bus.unplug(phone);
        if (how.port == 0) how.port = port;
        return bus.plug(kAccessory, how);
    }
    // Do pedido da pessoa até o aplicativo falar.
    Device& openChannel(Device& phone, Plug how = {}) {
        EXPECT_TRUE(asked(phone));
        const int port = bus.unplug(phone);
        if (how.port == 0) how.port = port;
        return comeBack(how);
    }
    // O aparelho que tinha sumido volta como acessório, e o aplicativo fala.
    Device& comeBack(const Plug& how) {
        const std::size_t before = seen.read([&] { return opened.size(); });
        Device& accessory = bus.plug(kAccessory, how);
        accessory.say(Bytes{1, 2, 3});
        EXPECT_TRUE(seen.wait([&] { return opened.size() > before; }));
        return accessory;
    }
    [[nodiscard]] ByteChannel& channel(std::size_t index = 0) {
        return *seen.read([&] { return opened.at(devices.at(index).id).channel.get(); });
    }
    void hangUp(const std::string& id) {
        Opened ending = seen.read([&] { return std::move(opened.extract(id).mapped()); });
    }

    Bus bus;
    Observed seen;
    std::vector<CableDevice> devices;
    std::map<std::string, Opened> opened;
    std::unique_ptr<UsbHost> host;
};

Bytes sequence(std::size_t size) {
    Bytes data(size);
    for (std::size_t i = 0; i < size; ++i) data[i] = static_cast<std::uint8_t>(i * 31 >> 3);
    return data;
}

} // namespace

TEST_F(UsbHostTest, DoCaboLigadoAoCanalAberto) {
    Device& phone = bus.plug(kPhone, {.serial = "R5CX", .product = "Tablet da sala"});
    start();
    ASSERT_TRUE(becomes(CableState::Found));
    seen.read([&] {
        EXPECT_EQ(devices.at(0).name, "Tablet da sala");
        EXPECT_EQ(devices.at(0).mark.size(), 16U);
        EXPECT_EQ(devices.at(0).mark.find("R5CX"), std::string::npos);
    });
    // Sem o pedido da pessoa, o aparelho não é tocado.
    EXPECT_TRUE(leftAlone(phone, Millis{300}));
    connect();
    Device& accessory = changeMode(phone);
    EXPECT_EQ(phone.identity.size(), 6U);
    EXPECT_EQ(phone.identity.at(0), "MultiDisplay");
    ASSERT_TRUE(becomes(CableState::WaitingApp));
    EXPECT_TRUE(seen.read([&] { return opened.empty(); }));

    const Bytes sent = sequence(100'000);
    for (std::size_t at = 0; at < sent.size(); at += 10'000) {
        accessory.say(Bytes(sent.begin() + static_cast<std::ptrdiff_t>(at),
                            sent.begin() + static_cast<std::ptrdiff_t>(at + 10'000)));
    }
    ASSERT_TRUE(seen.wait([&] { return !opened.empty(); }));
    EXPECT_TRUE(becomes(CableState::Connected));
    EXPECT_TRUE(seen.read([&] { return opened.begin()->second.asked; }));
    Bytes received;
    Bytes chunk(4'096);
    while (received.size() < sent.size()) {
        const std::size_t size = channel().read(chunk);
        ASSERT_GT(size, 0U);
        received.insert(received.end(), chunk.begin(),
                        chunk.begin() + static_cast<std::ptrdiff_t>(size));
    }
    EXPECT_EQ(received, sent);
    ASSERT_TRUE(channel().write(sent));
    EXPECT_EQ(accessory.read([&] { return accessory.heard; }), sent);
}

// O aparelho conhecido se conecta sozinho; o celular ligado só para carregar, não.
TEST_F(UsbHostTest, OpcaoAutomaticaSoValeParaQuemJaEConhecido) {
    const Plug known{.port = 1, .serial = "R5CX"};
    Device& first = bus.plug(kPhone, known);
    start();
    ASSERT_TRUE(becomes(CableState::Found));
    const std::string mark = seen.read([&] { return devices.at(0).mark; });
    bus.unplug(first);
    ASSERT_TRUE(seen.wait([&] { return devices.empty(); }));
    host->setAutomatic({mark});
    Device& other = bus.plug(kPhone, {.port = 2, .serial = "OUTRO"});
    Device& nameless = bus.plug(kPhone, {.port = 3});
    // Outra porta, mas o mesmo aparelho.
    Device& phone = bus.plug(kPhone, {.port = 4, .serial = "R5CX"});
    Device& accessory = openChannel(phone, {.serial = "R5CX"});
    EXPECT_FALSE(seen.read([&] { return opened.begin()->second.asked; }));
    EXPECT_TRUE(leftAlone(other, Millis{300}));
    EXPECT_TRUE(leftAlone(nameless, Millis{1}));

    // Depois que a pessoa encerra, ele volta ao modo comum e fica em paz até sair do cabo.
    hangUp(seen.read([&] { return opened.begin()->first; }));
    EXPECT_TRUE(accessory.wait([&] { return accessory.resets == 1; }));
    bus.unplug(accessory);
    Device& returned = bus.plug(kPhone, {.port = 4, .serial = "R5CX"});
    EXPECT_TRUE(leftAlone(returned, Millis{700}));
}

TEST_F(UsbHostTest, CaboQueSeSoltouVoltaSemNovoPedido) {
    Device& phone = bus.plug(kPhone, {.port = 1});
    start();
    connect();
    Device& accessory = openChannel(phone);
    Bytes chunk(16);
    ByteChannel& open = channel();
    EXPECT_EQ(open.read(chunk), 3U);
    bus.unplug(accessory);
    EXPECT_EQ(open.read(chunk), 0U);
    EXPECT_TRUE(open.closed());
    hangUp(seen.read([&] { return opened.begin()->first; }));
    EXPECT_TRUE(asked(bus.plug(kPhone, {.port = 1})));
}

// Ao acordar o computador, o cabo recomeça do zero: só volta sozinho quem estava conectado.
TEST_F(UsbHostTest, QuemEstavaConectadoEChamadoDeVolta) {
    const Plug known{.port = 1, .serial = "UM"};
    Device& phone = bus.plug(kPhone, known);
    start();
    connect();
    Device& accessory = openChannel(phone);
    const CableDevice view = seen.read([&] { return devices.at(0); });
    hangUp(view.id);
    ASSERT_TRUE(accessory.wait([&] { return accessory.resets == 1; }));
    bus.unplug(accessory);
    Device& back = bus.plug(kPhone, known);
    EXPECT_TRUE(leftAlone(back, Millis{300}));
    host->recall({view});
    Device& again = openChannel(back);
    EXPECT_FALSE(seen.read([&] { return opened.at(view.id).asked; }));

    // Quem demora a reaparecer já perdeu o lugar na lista, e é reconhecido pela marca.
    hangUp(view.id);
    bus.unplug(again);
    host->recall({{"99", "", view.mark, CableState::Connected}});
    Device& other = bus.plug(kPhone, {.port = 2, .serial = "DOIS"});
    EXPECT_TRUE(asked(bus.plug(kPhone, {.port = 3, .serial = "UM"})));
    EXPECT_TRUE(leftAlone(other, Millis{1}));
}

// O acessório da sessão anterior ainda pode estar no barramento, já de saída.
TEST_F(UsbHostTest, AcessorioDeSaidaNaoGastaOPedidoDeVolta) {
    const Plug known{.port = 1, .serial = "UM"};
    Device& phone = bus.plug(kPhone, known);
    start();
    connect();
    Device& accessory = openChannel(phone);
    const CableDevice view = seen.read([&] { return devices.at(0); });
    hangUp(view.id);
    ASSERT_TRUE(accessory.wait([&] { return accessory.resets == 1; }));
    host->recall({view});
    ASSERT_TRUE(becomes(CableState::WaitingApp));
    bus.unplug(accessory);
    EXPECT_TRUE(asked(bus.plug(kPhone, known)));
}

TEST_F(UsbHostTest, PedidoFeitoLogoDepoisDoFimNaoSePerde) {
    Device& phone = bus.plug(kPhone, {.port = 1});
    start();
    connect();
    openChannel(phone);
    const std::string id = idOf();
    Opened ending = seen.read([&] { return std::move(opened.extract(id).mapped()); });
    // Presa no aviso de um segundo aparelho, a thread do cabo recebe o fim e o pedido juntos.
    seen.read([&] {
        bus.plug(kPhone, {.port = 2});
        std::this_thread::sleep_for(Millis{200});
        ending.channel.reset();
        host->connect(id);
    });
    EXPECT_TRUE(becomes(CableState::WaitingApp));
}

TEST_F(UsbHostTest, PedidoFeitoDuranteOutraConexaoEAtendidoNaHora) {
    Device& first = bus.plug(kPhone, {.port = 1});
    Device& second = bus.plug(kPhone, {.port = 2});
    start();
    connect(1);
    ASSERT_TRUE(asked(second));
    Device& accessory = changeMode(second);
    ASSERT_TRUE(seen.wait([&] { return devices.at(1).state == CableState::WaitingApp; }));
    const std::string id = idOf(0);
    // Presa no aviso da conexão, a thread do cabo recebe o pedido no meio de uma volta.
    seen.read([&] {
        accessory.say(Bytes{1, 2, 3});
        std::this_thread::sleep_for(Millis{200});
        host->connect(id);
    });
    EXPECT_TRUE(first.wait([&] { return first.started; }, Millis{5'000}));
}

TEST_F(UsbHostTest, CaboQueSeSoltaAntesDoAplicativoNaoEncerraOPedido) {
    const Plug known{.port = 1, .serial = "UM"};
    Device* phone = &bus.plug(kPhone, known);
    start();
    connect();
    for (int i = 0; i < 3; ++i) {
        Device& accessory = changeMode(*phone);
        // O estado visto de fora ainda pode ser o da volta anterior.
        ASSERT_TRUE(accessory.wait([&] { return accessory.claimed; })) << i;
        ASSERT_TRUE(becomes(CableState::WaitingApp)) << i;
        bus.unplug(accessory);
        phone = &bus.plug(kPhone, known);
    }
    // Mas também não o repete sem fim, nem diz que o aparelho não serve.
    EXPECT_TRUE(leftAlone(*phone, Millis{500}));
    EXPECT_TRUE(becomes(CableState::Found));
}

TEST_F(UsbHostTest, AcessorioComDefeitoNaoEReabertoSemParar) {
    Device& phone = bus.plug(kPhone, {.port = 1});
    start();
    connect();
    ASSERT_TRUE(asked(phone));
    bus.unplug(phone);
    Gadget faulty = kAccessory;
    faulty.broken = true;
    Device& accessory = bus.plug(faulty, {.port = 1});
    ASSERT_TRUE(accessory.wait([&] { return accessory.resets == 1; }));
    EXPECT_FALSE(accessory.wait([&] { return accessory.resets > 1; }, Millis{500}));
}

TEST_F(UsbHostTest, DoisAparelhosFicamConectadosAoMesmoTempo) {
    Device& one = bus.plug(kPhone, {.port = 1, .serial = "UM", .product = "Um"});
    Device& two = bus.plug(kPhone, {.port = 2, .serial = "DOIS", .product = "Dois"});
    start();
    connect(0);
    connect(1);
    // Os dois mudam de modo juntos, e o segundo volta primeiro.
    ASSERT_TRUE(asked(one));
    ASSERT_TRUE(asked(two));
    bus.unplug(one);
    bus.unplug(two);
    Device& second = comeBack({.port = 2, .serial = "DOIS"});
    ASSERT_TRUE(seen.wait([&] { return devices.size() == 2; })); // o primeiro segue na lista
    Device& first = comeBack({.port = 1, .serial = "UM"});
    ASSERT_TRUE(seen.wait([&] {
        return std::ranges::count(devices, CableState::Connected, &CableDevice::state) == 2;
    }));
    seen.read([&] {
        EXPECT_EQ(devices.at(0).name, "Um");
        EXPECT_EQ(devices.at(1).name, "Dois");
    });
    Bytes chunk(16);
    EXPECT_EQ(channel(0).read(chunk), 3U);
    ASSERT_TRUE(channel(0).write(Bytes{7}));
    EXPECT_EQ(first.read([&] { return first.heard; }), Bytes{7});
    EXPECT_TRUE(second.read([&] { return second.heard.empty(); }));

    // O fim de um não mexe no outro.
    hangUp(idOf(1));
    EXPECT_TRUE(second.wait([&] { return second.resets == 1; }));
    EXPECT_FALSE(channel(0).closed());
    EXPECT_EQ(first.read([&] { return first.resets; }), 0);
}

// Um aparelho USB 3 volta como acessório no conector USB 2, que para o sistema é outra porta.
TEST_F(UsbHostTest, MudarDePortaAoMudarDeModoNaoCriaOutroAparelho) {
    for (const std::string& serial : {std::string("R5CX"), std::string()}) {
        opened.clear();
        host.reset();
        devices.clear();
        Device& phone = bus.plug(kPhone, {.serial = serial});
        start();
        connect();
        const std::string id = idOf();
        Device& accessory = openChannel(phone, {.port = 50, .serial = serial});
        seen.read([&] {
            ASSERT_EQ(devices.size(), 1U);
            EXPECT_EQ(devices[0].id, id);
        });
        bus.unplug(accessory);
    }
}

TEST_F(UsbHostTest, OutroAparelhoNaMesmaPortaComecaDoZero) {
    Device& phone = bus.plug(kPhone, {.port = 1, .serial = "UM"});
    start();
    connect();
    ASSERT_TRUE(asked(phone));
    const std::string id = idOf();
    host->cancel(id);
    bus.unplug(phone);
    Device& other = bus.plug(kPhone, {.port = 1, .serial = "DOIS"});
    ASSERT_TRUE(seen.wait([&] { return devices.size() == 1 && devices[0].id != id; }));
    EXPECT_TRUE(leftAlone(other, Millis{500}));
}

// Com a libudev 258 a 259.9, quem sai enquanto outro já ocupa a porta continua na lista da libusb.
TEST_F(UsbHostTest, QuemJaSaiuDaPortaNaoApareceAoLadoDoNovo) {
    Device& phone = bus.plug(kPhone, {.port = 1, .serial = "UM"});
    start();
    ASSERT_TRUE(becomes(CableState::Found));
    const std::string id = idOf();
    bus.replace(phone, "DOIS");
    EXPECT_TRUE(seen.wait([&] { return devices.size() == 1 && devices[0].id != id; }));
}

TEST_F(UsbHostTest, PedidoPerdidoNoCaminhoSeRepeteSozinho) {
    Device& phone = bus.plug(Gadget{.stumbles = 1}, {.port = 1});
    Device& deaf = bus.plug(Gadget{.stumbles = 100}, {.port = 2});
    start();
    connect(0);
    EXPECT_TRUE(asked(phone));
    // Mas não para sempre.
    connect(1);
    EXPECT_TRUE(seen.wait([&] { return devices.at(1).state == CableState::Unsupported; }));
    EXPECT_EQ(deaf.read([&] { return deaf.requests; }), 3);
}

TEST_F(UsbHostTest, DesistirDaEsperaDevolveOAparelho) {
    Device& phone = bus.plug(kPhone, {.port = 1});
    start();
    connect();
    Device& accessory = changeMode(phone);
    ASSERT_TRUE(becomes(CableState::WaitingApp));
    host->cancel(idOf());
    EXPECT_TRUE(accessory.wait([&] { return accessory.resets == 1; }));
    EXPECT_TRUE(becomes(CableState::Found));
    EXPECT_TRUE(seen.read([&] { return opened.empty(); }));
}

TEST_F(UsbHostTest, PedidoSemEscolhaEsperaOPrimeiroCelular) {
    Device& adapter = bus.plug(kAdapter);
    start();
    host->connectFirst();
    Device& phone = bus.plug(kPhone);
    EXPECT_TRUE(asked(phone));
    Device& another = bus.plug(kPhone);
    EXPECT_TRUE(leftAlone(another, Millis{500}));
    EXPECT_EQ(adapter.read([&] { return adapter.requests; }), 0);
}

TEST_F(UsbHostTest, AparelhoSemSuporteDizIssoSemAtrapalharOOutro) {
    bus.plug(kOldPhone);
    Device& phone = bus.plug(kPhone);
    start();
    connect(0);
    ASSERT_TRUE(becomes(CableState::Unsupported));
    connect(1);
    EXPECT_TRUE(asked(phone));
    // O motivo continua à vista.
    seen.read([&] { EXPECT_EQ(devices.at(0).state, CableState::Unsupported); });
}

TEST_F(UsbHostTest, AdaptadorSozinhoNaoPareceUmAparelhoNoCabo) {
    bus.plug(kAdapter);
    start();
    EXPECT_FALSE(seen.wait([&] { return !devices.empty(); }, Millis{500}));
}

// Leva 12 s: cada tentativa espera o prazo da troca de modo.
TEST_F(UsbHostTest, AparelhoQueNaoMudaDeModoNaoEReiniciadoSemFim) {
    const Plug same{.port = 1, .serial = "R5CX"};
    Device& first = bus.plug(kPhone, same);
    start();
    ASSERT_TRUE(becomes(CableState::Found));
    host->setAutomatic({seen.read([&] { return devices.at(0).mark; })});
    Device* phone = &first;
    for (int i = 0; i < 3; ++i) {
        ASSERT_TRUE(asked(*phone)) << i;
        bus.unplug(*phone);
        phone = &bus.plug(kPhone, same);
    }
    ASSERT_TRUE(becomes(CableState::Unsupported));
    EXPECT_TRUE(leftAlone(*phone, Millis{1'000}));
    // Só um novo pedido da pessoa recomeça.
    connect();
    EXPECT_TRUE(asked(*phone));
}
