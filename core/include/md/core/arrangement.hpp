// Encaixe das telas dos aparelhos nos monitores do computador. Quem posiciona as saídas e a mesa
// desenhada na janela fazem a mesma conta, e por isso o que se vê ao arrastar é o que se obtém.
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "md/core/types.hpp"

namespace md {

// Borda dos monitores em que a tela do aparelho encosta. No teclado, a direção da seta.
enum class Side : std::uint8_t { Right, Left, Above, Below };
// Que ponto das duas bordas coincide: o começo (em cima ou à esquerda), o meio ou o fim.
enum class Align : std::uint8_t { Start, Center, End };

// Lugar da tela do aparelho, descrito de modo a valer ainda que ela gire ou mude de escala.
struct Spot {
    Side side = Side::Right;
    std::optional<Align> align{}; // vazio: qualquer ponto daquela borda serve
    double shift = 0.0;           // distância até o alinhamento, em pontos da área de trabalho
    std::string neighbor{};       // onde encosta; ausente ou vazio, vale o mais externo
    friend bool operator==(const Spot&, const Spot&) = default;
};

// Um monitor do computador ou outra tela em que se pode encostar, nas coordenadas da área de trabalho.
struct Monitor {
    std::string name;
    RectF area;
};

// Onde fica uma tela de `size` pontos. Nunca se sobrepõe a um monitor e sempre deixa um trecho de
// borda em comum, por onde o ponteiro atravessa.
[[nodiscard]] RectF areaAt(const Spot& spot, Size size, std::span<const Monitor> monitors);

// Descreve uma área que já existe. Vazio quando ela não encosta em nenhum monitor.
[[nodiscard]] std::optional<Spot> spotOf(const RectF& area, std::span<const Monitor> monitors);

// O lugar livre mais próximo de uma área arrastada. A menos de `magnet` pontos de um alinhamento,
// ela se prende a ele.
[[nodiscard]] Spot nearestSpot(const RectF& dragged, std::span<const Monitor> monitors,
                               double magnet);

// O alinhamento seguinte em uma direção. Ao longo da borda, passa pelos três e vira a esquina;
// contra ela, vai para o lado oposto. Sem nada adiante, devolve o próprio lugar.
[[nodiscard]] Spot nextSpot(const Spot& from, Size size, std::span<const Monitor> monitors,
                            Side direction);

// ---- Vários aparelhos ----

// A tela de um aparelho entre as dos outros. Uma pode encostar na outra.
struct Guest {
    std::string name; // como as outras se referem a ela
    Spot spot;        // o lugar pedido
    RectF area;       // onde ela está; antes de ser arrumada, só o tamanho vale
};

// Põe cada tela no lugar pedido, seja qual for a ordem em que os aparelhos se conectaram: primeiro
// as que têm o vizinho presente, depois as que estão sem o seu. A ordem da lista só desempata.
void arrangeAll(std::span<Guest> guests, std::span<const Monitor> monitors);

// Leva uma delas ao lugar pedido. As outras ficam onde estão, e só a que perdeu o apoio se muda,
// para o lugar livre mais próximo.
void arrangeOne(std::span<Guest> guests, std::size_t moved, std::span<const Monitor> monitors);

// Diz onde cada uma ficou, sempre a partir de um monitor ou de uma tela já apoiada em um, para duas
// nunca dependerem uma da outra. Um pedido atendido continua com as mesmas palavras. Vazio para quem
// não encosta em nada.
[[nodiscard]] std::vector<std::optional<Spot>> spotsOf(std::span<const Guest> guests,
                                                       std::span<const Monitor> monitors);

[[nodiscard]] std::string_view toString(Side value);
[[nodiscard]] std::string_view toString(Align value);
[[nodiscard]] std::optional<Side> sideFromString(std::string_view text);
[[nodiscard]] std::optional<Align> alignFromString(std::string_view text);

} // namespace md
