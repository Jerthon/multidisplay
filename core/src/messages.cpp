// Leitura e escrita das mensagens. O que vem do outro lado só vale depois de passar pelos limites.
#include "md/core/messages.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <string>
#include <string_view>
#include <type_traits>

#include <nlohmann/json.hpp>

#include "md/core/clock.hpp"

namespace md::msg {

namespace {

// Lê o caractere UTF-8 do começo de `text`. Devolve o tamanho dele, ou zero se for inválido.
std::size_t readCharacter(std::string_view text, char32_t& value) {
    const auto first = static_cast<unsigned char>(text[0]);
    const std::size_t size = first < 0x80   ? 1
                             : first < 0xC0 ? 0
                             : first < 0xE0 ? 2
                             : first < 0xF0 ? 3
                                            : 4;
    if (size == 0 || size > text.size() || first > 0xF4) return 0;
    value = size == 1 ? first : first & (0x7FU >> size);
    for (std::size_t i = 1; i < size; ++i) {
        const auto next = static_cast<unsigned char>(text[i]);
        if ((next & 0xC0U) != 0x80U) return 0;
        value = value << 6U | (next & 0x3FU);
    }
    // Uma forma mais longa que o necessário serviria para esconder outro caractere.
    constexpr std::array<char32_t, 5> kSmallest{0, 0, 0x80, 0x800, 0x10000};
    const bool half = value >= 0xD800 && value <= 0xDFFF;
    return value < kSmallest[size] || value > 0x10FFFF || half ? 0 : size;
}

// Controles, invisíveis e marcas de direção: disfarçariam um nome na pergunta de pareamento.
bool isDeceptive(char32_t c) {
    return c < 0x20 || (c >= 0x7F && c < 0xA0) || c == 0x61C || (c >= 0x200B && c <= 0x200F) ||
           (c >= 0x2028 && c <= 0x202E) || (c >= 0x2060 && c <= 0x206F) || c == 0xFEFF ||
           (c >= 0xE0000 && c <= 0xE007F);
}

} // namespace

// Só copia caracteres inteiros: pedaços soltos poderiam se juntar e formar um que foi removido.
std::string sanitizeLabel(std::string_view text) {
    std::string clean;
    while (!text.empty()) {
        char32_t character = 0;
        const std::size_t size = readCharacter(text, character);
        if (size > 0 && !isDeceptive(character)) {
            if (clean.size() + size > kMaxLabel) break;
            clean += text.substr(0, size);
        }
        text.remove_prefix(std::max<std::size_t>(size, 1));
    }
    return clean;
}

namespace {

using Json = nlohmann::json;

constexpr std::size_t kMaxMessage = std::size_t{64} * 1024;
constexpr std::size_t kMaxName = 64;
constexpr std::size_t kMaxShort = 128;
constexpr std::size_t kMaxSdp = std::size_t{32} * 1024;
constexpr std::int32_t kMaxDimension = 8192;

// Declarados antes do Encoder: a busca de nomes dele não alcança o que vem depois.
using md::toString;
std::string_view toString(Intent value) {
    switch (value) {
    case Intent::Session: return "session";
    case Intent::PairWithToken: return "pair_token";
    case Intent::PairWithCode: return "pair_code";
    case Intent::Standby: return "standby";
    }
    return "session";
}
std::optional<Intent> intentFromString(std::string_view text) {
    for (const Intent value :
         {Intent::Session, Intent::PairWithToken, Intent::PairWithCode, Intent::Standby}) {
        if (toString(value) == text) return value;
    }
    return std::nullopt;
}

// Converte campos para JSON. A mesma função describe() alimenta este e o Decoder, então o que um
// lado escreve é exatamente o que o outro valida.
class Encoder {
  public:
    explicit Encoder(Json& json) : json_(json) {}

    // Parte dos valores vem de plataformas que informam de tudo, e o outro lado recusa a mensagem
    // inteira se um deles sair da faixa.
    template <class T>
    void number(const char* key, const T& value, double min, double max) {
        const auto read = static_cast<double>(value);
        json_[key] = read < min ? static_cast<T>(min) : read > max ? static_cast<T>(max) : value;
    }
    void flag(const char* key, const bool& value) { json_[key] = value; }
    void flagIfKnown(const char* key, const std::optional<bool>& value) {
        if (value) json_[key] = *value;
    }
    void text(const char* key, const std::string& value, std::size_t /*max*/) {
        json_[key] = value;
    }
    void label(const char* key, const std::string& value, std::size_t /*max*/) {
        json_[key] = value;
    }
    template <class E, class Parse>
    void name(const char* key, const E& value, Parse /*parse*/) {
        json_[key] = std::string(toString(value));
    }
    template <class T>
    void object(const char* key, const T& value) {
        Json child = Json::object();
        Encoder encoder(child);
        describe(encoder, const_cast<T&>(value)); // describe não altera ao codificar
        json_[key] = std::move(child);
    }
    void features(const char* key, const std::vector<Feature>& values) {
        Json list = Json::array();
        for (const Feature feature : values) list.push_back(std::string(toString(feature)));
        json_[key] = std::move(list);
    }

  private:
    Json& json_;
};

// Lê campos de um par não confiável. Qualquer desvio invalida a mensagem inteira.
class Decoder {
  public:
    explicit Decoder(const Json& json) : json_(json), ok_(json.is_object()) {}

    [[nodiscard]] bool ok() const { return ok_; }

    template <class T>
    void number(const char* key, T& value, double min, double max) {
        const Json* field = find(key);
        if (field == nullptr) return;
        if constexpr (std::is_floating_point_v<T>) {
            if (!field->is_number()) return fail();
            const double read = field->get<double>();
            if (!std::isfinite(read) || read < min || read > max) return fail();
            value = static_cast<T>(read);
        } else if constexpr (std::is_unsigned_v<T>) {
            // Inteiros negativos não podem virar valores enormes por conversão silenciosa.
            if (!field->is_number_unsigned()) return fail();
            const auto read = field->get<std::uint64_t>();
            if (read > std::numeric_limits<T>::max() || static_cast<double>(read) < min ||
                static_cast<double>(read) > max) {
                return fail();
            }
            value = static_cast<T>(read);
        } else {
            if (!field->is_number_integer()) return fail();
            // get<int64_t> de um sem sinal acima do limite daria a volta; a faixa é checada antes.
            const double approximate = field->get<double>();
            if (approximate < min || approximate > max) return fail();
            value = static_cast<T>(field->get<std::int64_t>());
        }
    }
    void flag(const char* key, bool& value) {
        const Json* field = find(key);
        if (field == nullptr) return;
        if (!field->is_boolean()) return fail();
        value = field->get<bool>();
    }
    // Campo que versões anteriores não mandam. Presente, segue a mesma regra dos outros.
    void flagIfKnown(const char* key, std::optional<bool>& value) {
        if (ok_ && json_.contains(key)) flag(key, value.emplace());
    }
    void text(const char* key, std::string& value, std::size_t max) {
        const Json* field = find(key);
        if (field == nullptr) return;
        if (!field->is_string()) return fail();
        const auto& read = field->get_ref<const std::string&>();
        if (read.size() > max) return fail();
        value = read;
    }
    // Texto escolhido pela outra pessoa e mostrado na interface.
    void label(const char* key, std::string& value, std::size_t max) {
        text(key, value, max);
        value = sanitizeLabel(value);
    }
    template <class E, class Parse>
    void name(const char* key, E& value, Parse parse) {
        const Json* field = find(key);
        if (field == nullptr) return;
        if (!field->is_string()) return fail();
        const auto parsed = parse(field->get_ref<const std::string&>());
        if (!parsed) return fail();
        value = *parsed;
    }
    template <class T>
    void object(const char* key, T& value) {
        const Json* field = find(key);
        if (field == nullptr) return;
        Decoder decoder(*field);
        describe(decoder, value);
        if (!decoder.ok()) fail();
    }
    void features(const char* key, std::vector<Feature>& values) {
        const Json* field = find(key);
        if (field == nullptr) return;
        if (!field->is_array() || field->size() > kFeatureCount) return fail();
        values.clear();
        for (const Json& item : *field) {
            if (!item.is_string()) return fail();
            const auto parsed = featureFromString(item.get_ref<const std::string&>());
            if (!parsed) return fail();
            values.push_back(*parsed);
        }
    }

  private:
    const Json* find(const char* key) {
        if (!ok_) return nullptr;
        const auto found = json_.find(key);
        if (found == json_.end()) {
            fail();
            return nullptr;
        }
        return &*found;
    }
    void fail() { ok_ = false; }

    const Json& json_;
    bool ok_;
};

std::optional<StreamId> videoStreamFromString(std::string_view text) {
    if (text == "screen") return StreamId::Screen;
    if (text == "camera") return StreamId::Camera;
    return std::nullopt;
}

constexpr double kU32 = std::numeric_limits<std::uint32_t>::max();
constexpr double kMaxTotal =
    9'007'199'254'740'991; // maior inteiro que cabe exato em um número JSON

// Cada describe() lista os campos uma única vez, com seus limites.
template <class V> void describe(V& v, Size& m) {
    v.number("w", m.width, 1, kMaxDimension);
    v.number("h", m.height, 1, kMaxDimension);
}
// Medida que o aparelho pode ainda não conhecer: zero vale, e quem recebe usa um valor padrão.
struct Measure {
    Size& size;
};
template <class V> void describe(V& v, Measure& m) {
    v.number("w", m.size.width, 0, kMaxDimension);
    v.number("h", m.size.height, 0, kMaxDimension);
}
template <class V> void describe(V& v, LinkHello& m) {
    v.number("protocol", m.protocol, 1, 1000);
    v.text("app", m.appVersion, 32);
    v.label("name", m.displayName, kMaxName);
    v.name("intent", m.intent, intentFromString);
    v.text("token", m.token, kMaxShort);
    v.flag("resume", m.resume);
}
template <class V> void describe(V& v, LinkWelcome& m) {
    v.number("protocol", m.protocol, 1, 1000);
    v.text("app", m.appVersion, 32);
    v.label("name", m.displayName, kMaxName);
    v.flag("known", m.known);
}
template <class V> void describe(V& v, LinkReject& m) {
    v.name("reason", m.reason, reasonFromString);
}
template <class V> void describe(V& v, PairCommit& m) {
    v.text("commitment", m.commitment, kMaxShort);
}
template <class V> void describe(V& v, PairNonce& m) {
    v.text("nonce", m.nonce, kMaxShort);
}
template <class V> void describe(V& v, PairReveal& m) {
    v.text("nonce", m.nonce, kMaxShort);
}
template <class V> void describe(V& v, PairConfirm& m) {
    v.flag("accepted", m.accepted);
}
template <class V> void describe(V& v, PairResult& m) {
    v.flag("accepted", m.accepted);
    v.name("reason", m.reason, reasonFromString);
}
template <class V> void describe(V& v, RtcDescription& m) {
    v.flag("offer", m.offer);
    v.text("sdp", m.sdp, kMaxSdp);
}
template <class V> void describe(V& v, RtcCandidate& m) {
    v.text("candidate", m.candidate, 512);
    v.text("mid", m.mid, 32);
}
template <class V> void describe(V& /*v*/, LinkReady& /*m*/) {}

template <class V> void describe(V& v, VideoCapability& m) {
    Measure max{m.maxSize};
    v.object("max", max);
    v.number("fps", m.maxFps, 0, 480);
    v.flag("hardware", m.hardware);
}
template <class V> void describe(V& v, DeviceCapabilities& m) {
    Measure panel{m.panel};
    v.object("panel", panel);
    v.number("dpi", m.densityDpi, 0, 2000);
    v.number("hz", m.refreshHz, 1, 480);
    v.number("touches", m.maxTouches, 0, 32);
    v.object("decoder", m.decoder);
    v.object("encoder", m.encoder);
    v.flag("front", m.frontCamera);
    v.flag("back", m.backCamera);
    v.flag("microphone", m.microphone);
}
template <class V> void describe(V& v, HostCapabilities& m) {
    v.features("features", m.features);
    v.text("speakers", m.speakersName, kMaxShort);
    v.text("microphone", m.microphoneName, kMaxShort);
    v.text("camera", m.cameraName, kMaxShort);
}
template <class V> void describe(V& v, ScreenConfig& m) {
    v.number("generation", m.generation, 0, kU32);
    v.number("layout", m.layout, 0, kU32);
    v.object("display", m.display);
    v.object("video", m.video);
    v.number("fps", m.fps, 1, 480);
}
template <class V> void describe(V& v, ScreenConfigAck& m) {
    v.number("layout", m.layout, 0, kU32);
}
template <class V> void describe(V& v, FeatureRequest& m) {
    v.name("feature", m.feature, featureFromString);
    v.flag("enable", m.enable);
    v.name("reason", m.reason, reasonFromString);
}
template <class V> void describe(V& v, FeatureUpdate& m) {
    v.name("feature", m.feature, featureFromString);
    v.name("state", m.state, featureStateFromString);
    v.name("reason", m.reason, reasonFromString);
    v.number("epoch", m.epoch, 0, kU32);
    v.flagIfKnown("wanted", m.wanted);
}
template <class V> void describe(V& v, Ping& m) {
    v.number("t", m.sent, 0, kMaxTimestampUs);
}
template <class V> void describe(V& v, Pong& m) {
    v.number("t", m.sent, 0, kMaxTimestampUs);
    v.number("rx", m.received, 0, kMaxTimestampUs);
    v.number("tx", m.replied, 0, kMaxTimestampUs);
}
template <class V> void describe(V& v, ReceiverReport& m) {
    v.name("stream", m.stream, videoStreamFromString);
    v.number("t", m.at, 0, kMaxTimestampUs);
    v.number("expected", m.expected, 0, kMaxTotal);
    v.number("lost", m.lost, 0, kMaxTotal);
    v.number("bytes", m.bytes, 0, kMaxTotal);
    v.number("queue", m.queueDelayUs, 0, kU32);
    v.number("latency", m.latencyUs, 0, kU32);
}
template <class V> void describe(V& v, ProfileUpdate& m) {
    v.name("profile", m.profile, qualityProfileFromString);
}
template <class V> void describe(V& v, QualityNotice& m) {
    v.name("stream", m.stream, videoStreamFromString);
    v.number("level", m.level, 0, 16);
    v.object("video", m.video);
    v.number("fps", m.fps, 0, 480);
    v.number("bitrate", m.bitrate, 0, kU32);
    v.name("cause", m.cause, reasonFromString);
}
template <class V> void describe(V& v, KeyframeRequest& m) {
    v.name("stream", m.stream, videoStreamFromString);
}
template <class V> void describe(V& v, CameraConfig& m) {
    v.number("epoch", m.epoch, 0, kU32);
    v.object("video", m.video);
    v.number("fps", m.fps, 1, 120);
    v.number("rotation", m.rotationDegrees, 0, 270);
    v.flag("front", m.front);
    v.number("limit", m.maxHeight, 240, 2160);
}
template <class V> void describe(V& v, CameraControl& m) {
    v.flag("front", m.front);
    v.number("height", m.maxHeight, 240, 2160);
}
template <class V> void describe(V& v, PanelChanged& m) {
    v.object("panel", m.panel);
    v.number("dpi", m.densityDpi, 0, 2000);
}
template <class V> void describe(V& v, ThermalUpdate& m) {
    v.number("status", m.status, 0, 6);
}
template <class V> void describe(V& v, Bye& m) {
    v.name("reason", m.reason, reasonFromString);
}

// Nome de cada mensagem no campo "type". Link e sessão usam prefixos distintos para que uma
// mensagem de sessão jamais seja aceita antes da autenticação.
template <class T> constexpr const char* kType = nullptr;
template <> constexpr const char* kType<LinkHello> = "link.hello";
template <> constexpr const char* kType<LinkWelcome> = "link.welcome";
template <> constexpr const char* kType<LinkReject> = "link.reject";
template <> constexpr const char* kType<PairCommit> = "link.pair_commit";
template <> constexpr const char* kType<PairNonce> = "link.pair_nonce";
template <> constexpr const char* kType<PairReveal> = "link.pair_reveal";
template <> constexpr const char* kType<PairConfirm> = "link.pair_confirm";
template <> constexpr const char* kType<PairResult> = "link.pair_result";
template <> constexpr const char* kType<RtcDescription> = "link.rtc_description";
template <> constexpr const char* kType<RtcCandidate> = "link.rtc_candidate";
template <> constexpr const char* kType<LinkReady> = "link.ready";
template <> constexpr const char* kType<DeviceCapabilities> = "device";
template <> constexpr const char* kType<HostCapabilities> = "host";
template <> constexpr const char* kType<ScreenConfig> = "screen_config";
template <> constexpr const char* kType<ScreenConfigAck> = "screen_ack";
template <> constexpr const char* kType<FeatureRequest> = "feature_request";
template <> constexpr const char* kType<FeatureUpdate> = "feature_update";
template <> constexpr const char* kType<Ping> = "ping";
template <> constexpr const char* kType<Pong> = "pong";
template <> constexpr const char* kType<ReceiverReport> = "report";
template <> constexpr const char* kType<ProfileUpdate> = "profile";
template <> constexpr const char* kType<QualityNotice> = "quality";
template <> constexpr const char* kType<KeyframeRequest> = "keyframe";
template <> constexpr const char* kType<CameraConfig> = "camera_config";
template <> constexpr const char* kType<CameraControl> = "camera_control";
template <> constexpr const char* kType<PanelChanged> = "panel";
template <> constexpr const char* kType<ThermalUpdate> = "thermal";
template <> constexpr const char* kType<Bye> = "bye";

template <class Variant>
Bytes encodeVariant(const Variant& message) {
    return std::visit(
        [](const auto& value) {
            using T = std::decay_t<decltype(value)>;
            Json json = Json::object();
            json["type"] = kType<T>;
            Encoder encoder(json);
            T copy = value;
            describe(encoder, copy);
            // Substitui UTF-8 inválido em vez de lançar: nomes vêm de fora do núcleo.
            const std::string text = json.dump(-1, ' ', false, Json::error_handler_t::replace);
            return Bytes(text.begin(), text.end());
        },
        message);
}

template <class T, class Variant>
bool tryDecode(std::string_view type, const Json& json, std::optional<Variant>& out) {
    if (type != kType<T>) return false;
    T value;
    Decoder decoder(json);
    describe(decoder, value);
    if (decoder.ok()) out = Variant(std::move(value));
    return true;
}

template <class... Ts>
std::optional<std::variant<Ts...>> decodeVariant(BytesView data,
                                                 std::type_identity<std::variant<Ts...>>) {
    if (data.empty() || data.size() > kMaxMessage) return std::nullopt;
    const Json json = Json::parse(data.begin(), data.end(), nullptr, false);
    if (!json.is_object()) return std::nullopt;
    const auto type = json.find("type");
    if (type == json.end() || !type->is_string()) return std::nullopt;

    std::optional<std::variant<Ts...>> result;
    const auto& name = type->template get_ref<const std::string&>();
    (void)(tryDecode<Ts>(name, json, result) || ...);
    return result;
}

} // namespace

Bytes encode(const LinkMessage& message) {
    return encodeVariant(message);
}
Bytes encode(const SessionMessage& message) {
    return encodeVariant(message);
}
std::optional<LinkMessage> decodeLink(BytesView data) {
    return decodeVariant(data, std::type_identity<LinkMessage>{});
}
std::optional<SessionMessage> decodeSession(BytesView data) {
    return decodeVariant(data, std::type_identity<SessionMessage>{});
}

} // namespace md::msg
