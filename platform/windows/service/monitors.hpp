// As telas criadas para os aparelhos, por meio do driver Virtual Display Driver.
#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <mutex>
#include <string>

#include "md/core/types.hpp"
#include "md/windows/monitor_pipe.hpp"

namespace md::win {

// Identificador que o Windows dá a um dispositivo criado por programa.
struct SoftwareDevice;

class Monitors {
  public:
    // `folder` guarda os ajustes que o driver lê. Só administradores podem escrever nela.
    explicit Monitors(std::filesystem::path folder) : folder_(std::move(folder)) {}
    ~Monitors();
    Monitors(const Monitors&) = delete;
    Monitors& operator=(const Monitors&) = delete;

    // Cria a tela do aparelho, ou a refaz quando ela não oferece este tamanho.
    [[nodiscard]] MonitorStatus show(std::uint32_t number, Size size);
    void remove(std::uint32_t number);

    // Desfaz o que ficou no registro do Windows.
    static void forget(const std::filesystem::path& folder);
    // Como o Windows chama a tela de um aparelho.
    [[nodiscard]] static std::wstring instance(std::uint32_t number);

  private:
    struct Monitor {
        Size size;
        SoftwareDevice* device = nullptr;
    };

    // Diz ao driver onde estão os ajustes. Falso quando eles são de outro programa.
    [[nodiscard]] bool claimDriver() const;
    [[nodiscard]] bool writeSettings(Size preferred) const;
    [[nodiscard]] MonitorStatus create(std::uint32_t number, Monitor& monitor) const;

    const std::filesystem::path folder_;
    std::mutex mutex_;
    std::map<std::uint32_t, Monitor> monitors_;
};

} // namespace md::win
