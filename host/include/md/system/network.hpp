// Rede local: placas que podem ser autorizadas e anúncio temporário do serviço.
#pragma once

#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace md {

// Placa de rede com endereço local, oferecida à pessoa como rota.
struct LanInterface {
    std::string name;    // como o sistema a identifica
    std::string address; // IPv4 privado
    bool wireless = false;
    bool phone = false; // a que um aparelho cria no cabo USB para dividir a internet dele
};

// Só placas físicas ativas e com endereço privado. Pontes de contêineres, máquinas virtuais e VPNs
// ficam de fora: o aparelho nunca estaria do outro lado.
[[nodiscard]] std::vector<LanInterface> lanInterfaces();

// Anúncio DNS-SD feito pelo serviço do sistema. Some da rede quando o objeto termina.
class ServiceAnnouncement {
  public:
    static constexpr const char* kType = "_multidisplay._tcp";

    // Anuncia somente na placa indicada. Nulo quando o sistema não oferece o serviço; nesse caso
    // restam o QR Code e o endereço digitado.
    [[nodiscard]] static std::unique_ptr<ServiceAnnouncement>
    publish(const std::string& adapter, const std::string& name, std::uint16_t port,
            const std::map<std::string, std::string>& details);
    ~ServiceAnnouncement();
    ServiceAnnouncement(const ServiceAnnouncement&) = delete;
    ServiceAnnouncement& operator=(const ServiceAnnouncement&) = delete;

  private:
    struct Impl;
    explicit ServiceAnnouncement(std::unique_ptr<Impl> impl);
    const std::unique_ptr<Impl> impl_;
};

} // namespace md
