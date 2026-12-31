// Placas de rede que alcançam outros aparelhos e o anúncio do serviço pelo próprio Windows.
#include "md/system/network.hpp"

#include <algorithm>
#include <array>
#include <mutex>
#include <string_view>
#include <utility>
#include <vector>

#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <windns.h>

#include "md/core/log.hpp"
#include "md/transport/socket.hpp"
#include "md/windows/win32.hpp"

namespace md {
namespace {

// A lista que o Windows devolve, um item depois do outro no mesmo bloco de memória.
class Adapters {
  public:
    Adapters() {
        constexpr ULONG kOptions = GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST |
                                   GAA_FLAG_SKIP_DNS_SERVER | GAA_FLAG_INCLUDE_GATEWAYS;
        ULONG size = 16 * 1024;
        ULONG result = ERROR_BUFFER_OVERFLOW;
        // Uma placa pode surgir entre saber o tamanho e receber a lista.
        for (int attempt = 0; attempt < 4 && result == ERROR_BUFFER_OVERFLOW; ++attempt) {
            block_.resize(size / sizeof(IP_ADAPTER_ADDRESSES) + 1);
            size = static_cast<ULONG>(block_.size() * sizeof(IP_ADAPTER_ADDRESSES));
            result = ::GetAdaptersAddresses(AF_INET, kOptions, nullptr, block_.data(), &size);
        }
        if (result != NO_ERROR) block_.clear();
    }
    [[nodiscard]] const IP_ADAPTER_ADDRESSES* first() const {
        return block_.empty() ? nullptr : block_.data();
    }

  private:
    std::vector<IP_ADAPTER_ADDRESSES> block_;
};

bool contains(const wchar_t* text, std::wstring_view part) {
    return text != nullptr && std::wstring_view(text).find(part) != std::wstring_view::npos;
}

// Só o que é ligado de verdade a uma rede. As redes internas de máquinas virtuais, contêineres e VPNs
// não alcançam o aparelho. A exceção é a placa que o Hyper-V põe no lugar da verdadeira quando a divide
// com as máquinas dele, e que se distingue das internas por ter um caminho para fora.
bool reachesOutside(const IP_ADAPTER_ADDRESSES& adapter) {
    MIB_IF_ROW2 row{};
    row.InterfaceLuid = adapter.Luid;
    if (::GetIfEntry2(&row) == NO_ERROR && row.InterfaceAndOperStatusFlags.HardwareInterface != 0) {
        return true;
    }
    return contains(adapter.Description, L"Hyper-V") && adapter.FirstGatewayAddress != nullptr;
}

// As que um celular cria no cabo quando divide a internet dele: Android antigo, Android recente e iPhone.
bool madeByPhone(const IP_ADAPTER_ADDRESSES& adapter) {
    return contains(adapter.Description, L"NDIS") || contains(adapter.Description, L"Ncm") ||
           contains(adapter.Description, L"Apple Mobile Device");
}

} // namespace

std::vector<LanInterface> lanInterfaces() {
    std::vector<LanInterface> found;
    const Adapters adapters;
    for (const IP_ADAPTER_ADDRESSES* adapter = adapters.first(); adapter != nullptr;
         adapter = adapter->Next) {
        if (adapter->OperStatus != IfOperStatusUp || !reachesOutside(*adapter)) continue;
        // Um segundo endereço na mesma placa não acrescenta escolha à pessoa.
        for (const IP_ADAPTER_UNICAST_ADDRESS* item = adapter->FirstUnicastAddress; item != nullptr;
             item = item->Next) {
            std::array<char, INET_ADDRSTRLEN> text{};
            const auto* address = reinterpret_cast<const sockaddr_in*>(item->Address.lpSockaddr);
            ::inet_ntop(AF_INET, &address->sin_addr, text.data(), text.size());
            if (!isLocalAddress(text.data())) continue;
            found.push_back({adapter->AdapterName, text.data(),
                             adapter->IfType == IF_TYPE_IEEE80211, madeByPhone(*adapter)});
            break;
        }
    }
    std::ranges::sort(found, {}, &LanInterface::name);
    return found;
}

// ---- Anúncio ----

namespace {

// O Windows registra e retira o anúncio no tempo dele. Isto vive até ele terminar, ainda que o agente já
// não queira mais o anúncio.
class Registration {
  public:
    // Falso quando o Windows recusa já no pedido.
    static bool start(const std::shared_ptr<Registration>& self, DWORD interfaceIndex,
                      PDNS_SERVICE_INSTANCE wanted) {
        self->interface_ = interfaceIndex;
        self->wanted_ = wanted;
        return request(self, wanted, ::DnsServiceRegister,
                       [](DWORD status, void* context, PDNS_SERVICE_INSTANCE instance) {
                           const auto own = take(context);
                           if (status != ERROR_SUCCESS) {
                               log::warn("rede", "o Windows não anunciou o serviço ({})", status);
                               return;
                           }
                           const std::lock_guard lock(own->mutex_);
                           own->registered_ = instance;
                           if (own->withdrawn_) withdrawLocked(own);
                       });
    }
    static void withdraw(const std::shared_ptr<Registration>& self) {
        const std::lock_guard lock(self->mutex_);
        self->withdrawn_ = true;
        if (self->registered_ != nullptr) withdrawLocked(self);
    }
    ~Registration() {
        ::DnsServiceFreeInstance(wanted_);
        if (registered_ != nullptr) ::DnsServiceFreeInstance(registered_);
    }

  private:
    using Function = decltype(&::DnsServiceRegister);

    static std::shared_ptr<Registration> take(void* context) {
        const std::unique_ptr<std::shared_ptr<Registration>> owner(
            static_cast<std::shared_ptr<Registration>*>(context));
        return *owner;
    }
    static bool request(const std::shared_ptr<Registration>& self, PDNS_SERVICE_INSTANCE instance,
                        Function function, PDNS_SERVICE_REGISTER_COMPLETE completed) {
        auto* const context = new std::shared_ptr<Registration>(self);
        DNS_SERVICE_REGISTER_REQUEST& request = self->request_;
        request = {};
        request.Version = DNS_QUERY_REQUEST_VERSION1;
        request.InterfaceIndex = self->interface_;
        request.pServiceInstance = instance;
        request.pRegisterCompletionCallback = completed;
        request.pQueryContext = context;
        if (function(&request, nullptr) == DNS_REQUEST_PENDING) return true;
        delete context;
        return false;
    }
    static void withdrawLocked(const std::shared_ptr<Registration>& self) {
        (void)request(self, self->registered_, ::DnsServiceDeRegister,
                      [](DWORD, void* context, PDNS_SERVICE_INSTANCE) { take(context); });
    }

    std::mutex mutex_;
    DWORD interface_ = 0;
    DNS_SERVICE_REGISTER_REQUEST request_{};
    PDNS_SERVICE_INSTANCE wanted_ = nullptr;
    PDNS_SERVICE_INSTANCE registered_ = nullptr; // como o Windows a anunciou
    bool withdrawn_ = false;
};

// O nome pelo qual este computador já responde na rede local.
std::wstring hostName() {
    std::array<wchar_t, 256> name{};
    auto size = static_cast<DWORD>(name.size());
    if (::GetComputerNameExW(ComputerNameDnsHostname, name.data(), &size) == 0) return {};
    return std::wstring(name.data(), size) + L".local";
}

DWORD indexOf(const std::string& adapterName) {
    const Adapters adapters;
    for (const IP_ADAPTER_ADDRESSES* adapter = adapters.first(); adapter != nullptr;
         adapter = adapter->Next) {
        if (adapterName == adapter->AdapterName) return adapter->IfIndex;
    }
    return 0;
}

} // namespace

struct ServiceAnnouncement::Impl {
    std::shared_ptr<Registration> registration;
};

ServiceAnnouncement::ServiceAnnouncement(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
ServiceAnnouncement::~ServiceAnnouncement() {
    Registration::withdraw(impl_->registration);
}

std::unique_ptr<ServiceAnnouncement>
ServiceAnnouncement::publish(const std::string& adapter, const std::string& name,
                             std::uint16_t port,
                             const std::map<std::string, std::string>& details) {
    const DWORD index = indexOf(adapter);
    const std::wstring host = hostName();
    if (index == 0 || host.empty()) return nullptr;
    // Um ponto separaria o nome em duas partes do endereço.
    std::wstring service = win::wide(name);
    std::ranges::replace(service, L'.', L' ');
    service += L"." + win::wide(kType) + L".local";

    std::vector<std::wstring> texts;
    for (const auto& [key, value] : details) {
        texts.push_back(win::wide(key));
        texts.push_back(win::wide(value));
    }
    std::vector<const wchar_t*> keys;
    std::vector<const wchar_t*> values;
    for (std::size_t i = 0; i < texts.size(); i += 2) {
        keys.push_back(texts[i].c_str());
        values.push_back(texts[i + 1].c_str());
    }
    const PDNS_SERVICE_INSTANCE instance =
        ::DnsServiceConstructInstance(service.c_str(), host.c_str(), nullptr, nullptr, port, 0, 0,
                                      static_cast<DWORD>(keys.size()), keys.data(), values.data());
    if (instance == nullptr) return nullptr;
    auto registration = std::make_shared<Registration>();
    if (!Registration::start(registration, index, instance)) return nullptr;
    return std::unique_ptr<ServiceAnnouncement>(
        new ServiceAnnouncement(std::make_unique<Impl>(std::move(registration))));
}

} // namespace md
