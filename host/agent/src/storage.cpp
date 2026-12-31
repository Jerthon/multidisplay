#include "storage.hpp"

#include <fstream>
#include <sstream>

#include "md/core/log.hpp"
#include "process.hpp"

namespace md {

Storage::Storage() : directory_(process::configDirectory()) {}

std::string Storage::read(const std::string& name) const {
    std::ifstream file(directory_ / name, std::ios::binary);
    std::ostringstream content;
    content << file.rdbuf();
    return content.str();
}

bool Storage::write(const std::string& name, const std::string& content) {
    const std::lock_guard lock(mutex_);
    if (process::replaceFile(directory_ / name, content)) return true;
    log::error("agente", "não foi possível gravar {}", name);
    return false;
}

} // namespace md
