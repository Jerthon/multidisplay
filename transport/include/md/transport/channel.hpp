// Canal de bytes ordenado e confiável, sem segurança própria: soquete TCP, acessório USB do Android
// ou transferências em bloco no PC. O TLS sempre roda por cima dele.
#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <utility>

#include "md/core/bytes.hpp"
#include "md/core/clock.hpp"

namespace md {

class ByteChannel {
  public:
    ByteChannel() = default;
    ByteChannel(const ByteChannel&) = delete;
    ByteChannel& operator=(const ByteChannel&) = delete;
    virtual ~ByteChannel() = default;

    // Espera e lê o que houver. Zero significa canal encerrado ou prazo vencido.
    virtual std::size_t read(std::span<std::uint8_t> out) = 0;
    // Só retorna depois de entregar tudo ao sistema, ou falso se o canal encerrou.
    virtual bool write(BytesView data) = 0;
    // Instante do SteadyClock a partir do qual read() desiste. Vazio remove o prazo.
    virtual void setReadDeadline(std::optional<Micros> deadline) = 0;
    // Libera leituras e escritas em espera. Pode ser chamado de qualquer thread.
    virtual void close() = 0;
    [[nodiscard]] virtual bool closed() const = 0;
};

// Permite cancelar, de fora, um canal que já foi entregue ao TLS.
class SharedChannel final : public ByteChannel {
  public:
    explicit SharedChannel(std::shared_ptr<ByteChannel> inner) : inner_(std::move(inner)) {}
    std::size_t read(std::span<std::uint8_t> out) override { return inner_->read(out); }
    bool write(BytesView data) override { return inner_->write(data); }
    void setReadDeadline(std::optional<Micros> deadline) override {
        inner_->setReadDeadline(deadline);
    }
    void close() override { inner_->close(); }
    [[nodiscard]] bool closed() const override { return inner_->closed(); }

  private:
    std::shared_ptr<ByteChannel> inner_;
};

} // namespace md
