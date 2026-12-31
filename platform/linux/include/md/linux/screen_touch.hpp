// Toque em uma tela virtual, pelo canal de entrada que o portal concedeu. O compositor só aceita
// posições dentro das regiões que ele próprio anuncia, e só a da nossa tela é usada.
#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>

#include "md/core/touch.hpp"
#include "md/linux/portal.hpp"

namespace md {

class ScreenTouch : public TouchInjector {
  public:
    // Informa, na thread do canal, se há uma região pronta para receber toques.
    using Changed = std::function<void(bool ready)>;

    // O jeito de tocar depende do ambiente em uso.
    [[nodiscard]] static std::unique_ptr<ScreenTouch> open(UniqueFd channel, std::string mappingId,
                                                           Changed changed);

    // Solta os dedos e recusa os próximos enquanto durar qualquer uma das mudanças. O ambiente
    // troca o dispositivo de toque junto com a tela, e o contato que atravessasse a troca ficaria
    // preso para sempre no programa tocado.
    enum class Change : std::uint8_t { Picture, Placement };
    virtual void hold(Change change, bool ongoing) = 0;

    // O dispositivo pode ser trocado com a tela no mesmo lugar: até `resume()`, os próximos toques
    // esperam em vez de se perder. Falso, sem efeito nenhum, se não for a hora.
    [[nodiscard]] virtual bool suspend() { return true; }
    // `answered` diz se a imagem nova já veio, prova de que o ambiente passou pela troca.
    virtual void resume(bool /*answered*/) {}

    // Região lógica da saída virtual na área de trabalho.
    [[nodiscard]] virtual std::optional<RectF> region() const = 0;
};

} // namespace md
