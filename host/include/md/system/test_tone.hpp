// Dois bipes na saída de som de um aparelho, tocados como faria qualquer programa: comprovam o caminho
// completo até ele.
#pragma once

#include <memory>
#include <string>

namespace md {

class TestTone {
  public:
    // `speakers` identifica a saída para o sistema, como em DeviceName. Nulo sem serviço de som.
    // Termina sozinho; destruir interrompe.
    [[nodiscard]] static std::unique_ptr<TestTone> play(const std::string& speakers);
    ~TestTone();
    TestTone(const TestTone&) = delete;
    TestTone& operator=(const TestTone&) = delete;

  private:
    struct Impl;
    explicit TestTone(std::unique_ptr<Impl> impl);
    const std::unique_ptr<Impl> impl_;
};

} // namespace md
