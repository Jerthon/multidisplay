// Mensagens de controle trocadas entre Host e aparelho. São JSON por serem raras, fáceis de
// evoluir e de inspecionar. Mídia e toque usam formatos binários próprios.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "md/core/bytes.hpp"
#include "md/core/types.hpp"

namespace md::msg {

// ---- Fase de enlace: antes de existir uma sessão. Só estas mensagens são aceitas nela. ----

// O que o aparelho quer fazer ao conectar. Em Standby ele só diz que está por perto, e espera que o
// chamem.
enum class Intent : std::uint8_t { Session, PairWithToken, PairWithCode, Standby };

// Primeira mensagem do aparelho. O nome é escolhido pela pessoa e serve só para exibição.
struct LinkHello {
    std::uint32_t protocol = kProtocolVersion;
    std::string appVersion;
    std::string displayName;
    Intent intent = Intent::Session;
    std::string token; // código de uso único do QR; vazio nos demais casos
    // Retomada automática depois de uma queda, sem ação da pessoa.
    bool resume = false;
};

// Resposta do Host. `known` diz se ele já confia no certificado apresentado.
struct LinkWelcome {
    std::uint32_t protocol = kProtocolVersion;
    std::string appVersion;
    std::string displayName;
    bool known = false;
};

// Recusa, com o motivo que o outro lado mostra à pessoa.
struct LinkReject {
    Reason reason = Reason::Internal;
};

// Conferência numérica com compromisso prévio: ninguém escolhe o número depois de ver o do outro.
struct PairCommit {
    std::string commitment;
};
// Sorteio do outro lado, enviado só depois de receber o compromisso.
struct PairNonce {
    std::string nonce;
};
// Abre o compromisso. Quem o recebe confere antes de mostrar o número.
struct PairReveal {
    std::string nonce;
};
// Confirmação da pessoa deste lado.
struct PairConfirm {
    bool accepted = false;
};
// Resultado final, que vale para os dois lados.
struct PairResult {
    bool accepted = false;
    Reason reason = Reason::None;
};

// Sinalização WebRTC, sempre dentro do enlace TLS já autenticado.
struct RtcDescription {
    bool offer = false;
    std::string sdp;
};
// Caminho de rede descoberto depois da descrição.
struct RtcCandidate {
    std::string candidate;
    std::string mid;
};
// No cabo, o enlace autenticado passa a transportar a sessão. De quem está por perto é sinal de vida,
// e para ele, um convite.
struct LinkReady {};

using LinkMessage =
    std::variant<LinkHello, LinkWelcome, LinkReject, PairCommit, PairNonce, PairReveal, PairConfirm,
                 PairResult, RtcDescription, RtcCandidate, LinkReady>;

// ---- Fase de sessão ----

// Capacidade de um codec no aparelho, obtida da plataforma e tratada só como indicação inicial.
struct VideoCapability {
    Size maxSize;
    std::int32_t maxFps = 0;
    bool hardware = false;
};

#ifdef _WIN32
#undef DeviceCapabilities // o cabeçalho do Windows tem uma macro com este nome
#endif
// O que o aparelho tem e suporta. O Host escolhe a tela e a qualidade a partir daqui.
struct DeviceCapabilities {
    Size panel;                  // pixels físicos na orientação atual
    std::int32_t densityDpi = 0; // para sugerir a escala do sistema no PC
    std::int32_t refreshHz = 60; // a maior taxa do painel
    std::int32_t maxTouches = 0;
    VideoCapability decoder;
    VideoCapability encoder;
    bool frontCamera = false;
    bool backCamera = false;
    bool microphone = false;
};

// Nomes exibidos no PC, para a pessoa saber o que escolher no programa de reunião (RF16).
struct HostCapabilities {
    std::vector<Feature> features; // funções que esta máquina consegue oferecer
    std::string speakersName;
    std::string microphoneName;
    std::string cameraName;
};

// Descreve a tela transmitida. `layout` muda a cada geometria; toques de outro layout são
// ignorados até o aparelho confirmar o novo.
struct ScreenConfig {
    std::uint32_t generation = 0;
    std::uint32_t layout = 0;
    Size display; // área lógica no PC
    Size video;   // pixels realmente codificados
    std::int32_t fps = 0;
};
// O decodificador está pronto; só agora o Host começa a enviar quadros.
struct ScreenConfigAck {
    std::uint32_t layout = 0;
};

// Pedido do lado que não é dono do recurso. Ligar exige aprovação; desligar vale na hora.
struct FeatureRequest {
    Feature feature = Feature::Touch;
    bool enable = false;
    Reason reason = Reason::UserRequest; // por que desligar, para o dono explicar à pessoa
};
// Situação oficial, sempre anunciada pelo dono. `epoch` cresce a cada ativação.
struct FeatureUpdate {
    Feature feature = Feature::Touch;
    FeatureState state = FeatureState::Off;
    Reason reason = Reason::None;
    std::uint32_t epoch = 0;
    // Continua marcada por uma pessoa, mesmo desligada. Até a 0.1.3 ninguém informava.
    std::optional<bool> wanted = std::nullopt;
};

// Prova de vida e amostra de relógio. Tempos em microssegundos do relógio de quem mede.
struct Ping {
    std::uint64_t sent = 0;
};
// Resposta ao Ping. Os dois instantes locais descontam o tempo gasto para responder.
struct Pong {
    std::uint64_t sent = 0;     // devolvido como veio
    std::uint64_t received = 0; // quando o Ping chegou
    std::uint64_t replied = 0;  // quando o Pong saiu
};

// O que chegou de um fluxo de vídeo. Os totais são da sessão inteira: um relatório pode se perder
// sem esconder nada do seguinte.
struct ReceiverReport {
    StreamId stream = StreamId::Screen;
    std::uint64_t at = 0;       // relógio de quem recebe, em microssegundos
    std::uint64_t expected = 0; // pacotes que deveriam ter chegado
    std::uint64_t lost = 0;     // os que precisaram ser pedidos de novo
    std::uint64_t bytes = 0;
    std::uint32_t queueDelayUs = 0;
    std::uint32_t latencyUs = 0; // da captura à apresentação, com relógios alinhados
};

// Perfil escolhido em qualquer um dos lados.
struct ProfileUpdate {
    QualityProfile profile = QualityProfile::Automatic;
};

// Qualidade em vigor e a causa da redução, para as duas interfaces mostrarem o mesmo.
struct QualityNotice {
    StreamId stream = StreamId::Screen;
    std::int32_t level = 0;
    Size video;
    std::int32_t fps = 0;
    std::uint32_t bitrate = 0;
    Reason cause = Reason::None;
};

// Quem perdeu uma referência pede um quadro completo.
struct KeyframeRequest {
    StreamId stream = StreamId::Screen;
};

// Descreve a câmera transmitida. A rotação é a que o Host deve aplicar antes de publicar.
struct CameraConfig {
    std::uint32_t epoch = 0;
    Size video;
    std::int32_t fps = 0;
    std::int32_t rotationDegrees = 0;
    bool front = true;
    std::int32_t maxHeight = 720; // limite escolhido; o tamanho em uso pode ser menor
};
// Preferência enviada pelo Host. Não liga a câmera, apenas ajusta a que estiver ligada.
struct CameraControl {
    bool front = true;
    std::int32_t maxHeight = 720;
};

// O aparelho mudou de orientação ou de tamanho e pede uma área compatível.
struct PanelChanged {
    Size panel;
    std::int32_t densityDpi = 0;
};

// Temperatura na escala de sete níveis do Android (0 normal, 6 desligamento).
struct ThermalUpdate {
    std::int32_t status = 0;
};

// Despedida. Sem ela, o fim da conexão é uma queda e a tela fica reservada.
struct Bye {
    Reason reason = Reason::UserRequest;
};

using SessionMessage = std::variant<DeviceCapabilities, HostCapabilities, ScreenConfig,
                                    ScreenConfigAck, FeatureRequest, FeatureUpdate, Ping, Pong,
                                    ReceiverReport, ProfileUpdate, QualityNotice, KeyframeRequest,
                                    CameraConfig, CameraControl, PanelChanged, ThermalUpdate, Bye>;

// Maior nome que cabe nas mensagens e também em um anúncio na rede (RFC 6763).
inline constexpr std::size_t kMaxLabel = 63;

// Remove de um nome vindo de fora controles, caracteres invisíveis, marcas de direção e bytes que
// não formam UTF-8: permitiriam falsificar o que a pessoa lê ao confirmar um pareamento. O que
// passa de kMaxLabel é cortado em um caractere inteiro.
[[nodiscard]] std::string sanitizeLabel(std::string_view text);

// Serializa para o fio.
[[nodiscard]] Bytes encode(const LinkMessage& message);
[[nodiscard]] Bytes encode(const SessionMessage& message);

// Valida tipo, faixa e tamanho de cada campo. Vazio quando a mensagem é inválida ou de outra fase.
[[nodiscard]] std::optional<LinkMessage> decodeLink(BytesView data);
[[nodiscard]] std::optional<SessionMessage> decodeSession(BytesView data);

} // namespace md::msg
