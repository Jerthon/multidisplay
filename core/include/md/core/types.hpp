// Vocabulário comum aos dois lados da sessão: papéis, fluxos, recursos e motivos.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

namespace md {

// Versão do protocolo. Muda somente quando dois lados deixam de se entender.
inline constexpr std::uint32_t kProtocolVersion = 1;

// Lado da sessão. O Host é o computador; o Device é o celular ou tablet.
enum class Role : std::uint8_t { Host, Device };

// Canais lógicos transportados. O valor numérico vai no fio e não pode ser reaproveitado.
enum class StreamId : std::uint8_t {
    Control = 0,
    Touch = 1,
    Playback = 2,
    Microphone = 3,
    Screen = 4,
    Camera = 5,
};
inline constexpr std::size_t kStreamCount = 6;

// Funções que a pessoa liga e desliga de forma independente (RF13).
enum class Feature : std::uint8_t { Screen, Touch, Playback, Microphone, Camera };
inline constexpr std::size_t kFeatureCount = 5;
inline constexpr std::array<Feature, kFeatureCount> kAllFeatures{
    Feature::Screen, Feature::Touch, Feature::Playback, Feature::Microphone, Feature::Camera};

// Situação de uma função. Requested existe para a interface mostrar que aguarda o outro lado.
enum class FeatureState : std::uint8_t { Unavailable, Off, Requested, On };

// Prioridade escolhida pela pessoa quando não dá para manter nitidez e movimento.
enum class QualityProfile : std::uint8_t { Automatic, Reading, Fluidity };

// Caminho físico em uso. Só um fica ativo por vez.
enum class RouteKind : std::uint8_t { Usb, Lan };

// Explicação de encerramentos, recusas e reduções, para a interface nunca dizer só "erro".
enum class Reason : std::uint8_t {
    None,
    UserRequest,
    PermissionDenied,
    SensorBusy,
    Unsupported,
    LinkLost,
    Unreachable, // o aparelho nem chegou a falar com o PC; nunca trafega
    Background,
    Locked,
    Revoked,
    Timeout,
    ProtocolError,
    NotPaired,
    Busy,
    Congestion,
    Thermal,
    Performance,
    Replaced,
    Internal,
};

// Dimensões em pixels ou em pontos lógicos, conforme o nome de quem a usa.
struct Size {
    std::int32_t width = 0;
    std::int32_t height = 0;

    [[nodiscard]] constexpr bool valid() const { return width > 0 && height > 0; }
    [[nodiscard]] constexpr Size transposed() const { return {height, width}; }
    [[nodiscard]] constexpr bool portrait() const { return height > width; }
    friend constexpr bool operator==(const Size&, const Size&) = default;
};

// Posição em pixels, em pontos lógicos ou como fração de uma área.
struct PointF {
    double x = 0.0;
    double y = 0.0;
    friend constexpr bool operator==(const PointF&, const PointF&) = default;
};

// Área de uma tela ou de uma imagem, na mesma unidade das posições nela.
struct RectF {
    double x = 0.0;
    double y = 0.0;
    double width = 0.0;
    double height = 0.0;

    // Borda direita e inferior exclusivas, para que duas saídas vizinhas nunca disputem um ponto.
    [[nodiscard]] constexpr bool contains(PointF p) const {
        return p.x >= x && p.y >= y && p.x < x + width && p.y < y + height;
    }
    friend constexpr bool operator==(const RectF&, const RectF&) = default;
};

// Fluxo que transporta os dados de uma função.
[[nodiscard]] constexpr StreamId streamOf(Feature feature) {
    switch (feature) {
    case Feature::Screen: return StreamId::Screen;
    case Feature::Touch: return StreamId::Touch;
    case Feature::Playback: return StreamId::Playback;
    case Feature::Microphone: return StreamId::Microphone;
    case Feature::Camera: return StreamId::Camera;
    }
    return StreamId::Control;
}

// Função a que um fluxo pertence. Controle não pertence a nenhuma.
[[nodiscard]] constexpr std::optional<Feature> featureOf(StreamId stream) {
    switch (stream) {
    case StreamId::Screen: return Feature::Screen;
    case StreamId::Touch: return Feature::Touch;
    case StreamId::Playback: return Feature::Playback;
    case StreamId::Microphone: return Feature::Microphone;
    case StreamId::Camera: return Feature::Camera;
    case StreamId::Control: break;
    }
    return std::nullopt;
}

// Lado que gera os dados do fluxo. Receber mídia do lado errado é violação de protocolo.
[[nodiscard]] constexpr Role producerOf(Feature feature) {
    return feature == Feature::Screen || feature == Feature::Playback ? Role::Host : Role::Device;
}

// Lado que pode autorizar a função: sempre o dono do recurso exposto. O toque pertence ao
// computador, pois é ele que passa a ser controlado.
[[nodiscard]] constexpr Role ownerOf(Feature feature) {
    return feature == Feature::Microphone || feature == Feature::Camera ? Role::Device : Role::Host;
}

// Funções que jamais religam sozinhas depois de uma queda, pausa ou bloqueio (RF14, T09).
[[nodiscard]] constexpr bool isSensitive(Feature feature) {
    return feature == Feature::Touch || feature == Feature::Microphone ||
           feature == Feature::Camera;
}

[[nodiscard]] constexpr Role opposite(Role role) {
    return role == Role::Host ? Role::Device : Role::Host;
}

[[nodiscard]] constexpr std::size_t index(Feature feature) {
    return static_cast<std::size_t>(feature);
}
[[nodiscard]] constexpr std::size_t index(StreamId stream) {
    return static_cast<std::size_t>(stream);
}

// Nomes estáveis usados no protocolo, na API local e nas métricas.
[[nodiscard]] std::string_view toString(Feature value);
[[nodiscard]] std::string_view toString(FeatureState value);
[[nodiscard]] std::string_view toString(QualityProfile value);
[[nodiscard]] std::string_view toString(RouteKind value);
[[nodiscard]] std::string_view toString(Reason value);
[[nodiscard]] std::string_view toString(StreamId value);

[[nodiscard]] std::optional<Feature> featureFromString(std::string_view text);
[[nodiscard]] std::optional<FeatureState> featureStateFromString(std::string_view text);
[[nodiscard]] std::optional<QualityProfile> qualityProfileFromString(std::string_view text);
[[nodiscard]] std::optional<Reason> reasonFromString(std::string_view text);

} // namespace md
