// Arquivos do agente na pasta de preferências da conta. A chave privada não passa por aqui.
#pragma once

#include <filesystem>
#include <mutex>
#include <string>

namespace md {

class Storage {
  public:
    Storage();

    // Vazio quando o arquivo ainda não existe.
    [[nodiscard]] std::string read(const std::string& name) const;
    bool write(const std::string& name, const std::string& content);

  private:
    const std::filesystem::path directory_;
    std::mutex mutex_;
};

} // namespace md
