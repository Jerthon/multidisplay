// Funções chamadas pelo Kotlin. A tabela é registrada na carga da biblioteca: uma assinatura
// divergente falha na abertura do aplicativo, e não no meio de uma reunião.
#include <array>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include <android/log.h>
#include <android/native_window_jni.h>
#include <jni.h>
#include <nlohmann/json.hpp>

#include "accessory_channel.hpp"
#include "device_bridge.hpp"
#include "jni_support.hpp"
#include "md/core/log.hpp"
#include "md/transport/pairing.hpp"

using namespace md;
using namespace md::android;

namespace {

constexpr const char* kEngineClass = "br/multidisplay/android/core/NativeEngine";
constexpr const char* kLogTag = "MultiDisplay";

DeviceBridge& bridge(jlong handle) {
    return *reinterpret_cast<DeviceBridge*>(handle);
}
DeviceEngine& engine(jlong handle) {
    return bridge(handle).engine();
}

void writeLog(log::Level level, std::string_view component, std::string_view message) {
    constexpr std::array kPriorities{ANDROID_LOG_DEBUG, ANDROID_LOG_INFO, ANDROID_LOG_WARN,
                                     ANDROID_LOG_ERROR};
    const std::string line = std::string(component) + ": " + std::string(message);
    __android_log_write(kPriorities[static_cast<std::size_t>(level)], kLogTag, line.c_str());
}

// ---- Vida do motor ----

jbyteArray newIdentity(JNIEnv* env, jclass) {
    const auto identity = Identity::create();
    if (!identity) return nullptr;
    std::string pem = identity->secretPem();
    const jbyteArray bytes = toBytes(env, pem);
    wipe(pem);
    return bytes;
}

// Zero quando o segredo não pode ser lido; quem chama cria uma identidade nova.
jlong create(JNIEnv* env, jclass, jobject listener, jbyteArray secret, jbyteArray name,
             jbyteArray trusted) {
    std::string pem = toText(env, secret);
    auto identity = Identity::fromSecretPem(pem);
    wipe(pem);
    if (!identity) return 0;
    auto* const created = new DeviceBridge(env, listener, std::move(*identity), toText(env, name),
                                           toText(env, trusted));
    return reinterpret_cast<jlong>(created);
}

void destroy(JNIEnv*, jclass, jlong handle) {
    delete &bridge(handle);
}

void setVerbose(JNIEnv*, jclass, jboolean verbose) {
    log::setLevel(verbose == JNI_TRUE ? log::Level::Debug : log::Level::Info);
}

// ---- Conexão ----

jboolean connectAddress(JNIEnv* env, jclass, jlong handle, jbyteArray address,
                        jboolean allowPairing) {
    const auto endpoint = Endpoint::parse(toText(env, address));
    // O produto só funciona na rede local; um endereço público é sempre engano ou armadilha.
    if (!endpoint || !isLocalAddress(endpoint->address)) return JNI_FALSE;
    engine(handle).connect(*endpoint, allowPairing == JNI_TRUE);
    return JNI_TRUE;
}

jboolean connectInvite(JNIEnv* env, jclass, jlong handle, jbyteArray uri) {
    const auto invite = Invite::parse(toText(env, uri));
    if (!invite) return JNI_FALSE;
    engine(handle).connect(*invite);
    return JNI_TRUE;
}

jboolean isInvite(JNIEnv* env, jclass, jbyteArray uri) {
    return Invite::parse(toText(env, uri)) ? JNI_TRUE : JNI_FALSE;
}

void connectUsb(JNIEnv*, jclass, jlong handle, jint descriptor, jboolean allowPairing) {
    engine(handle).connect(std::make_unique<AccessoryChannel>(descriptor),
                           allowPairing == JNI_TRUE);
}

// `hosts`: os PCs pareados e o último endereço de cada um, [{"id", "address"}].
void standBy(JNIEnv* env, jclass, jlong handle, jbyteArray hosts) {
    std::vector<KnownHost> known;
    for (const auto& item : nlohmann::json::parse(toText(env, hosts))) {
        const auto id = fingerprintFromHex(item.at("id").get<std::string>());
        const auto address = Endpoint::parse(item.at("address").get<std::string>());
        if (id && address && isLocalAddress(address->address)) known.push_back({*id, *address});
    }
    engine(handle).standBy(std::move(known));
}

void disconnect(JNIEnv*, jclass, jlong handle) {
    engine(handle).disconnect();
}

void answerPairing(JNIEnv*, jclass, jlong handle, jboolean accepted) {
    engine(handle).answerPairing(accepted == JNI_TRUE);
}

void forget(JNIEnv* env, jclass, jlong handle, jstring id) {
    if (const auto host = fingerprintFromHex(toName(env, id))) engine(handle).forget(*host);
}

void askAgain(JNIEnv* env, jclass, jlong handle, jstring id) {
    if (const auto host = fingerprintFromHex(toName(env, id))) engine(handle).askAgain(*host);
}

// `allowed`: o que o computador liga sem perguntar, por ter permissão ou por ter ficado marcado.
jbyteArray trustedHosts(JNIEnv* env, jclass, jlong handle) {
    nlohmann::json list = nlohmann::json::array();
    for (const TrustedPeer& peer : engine(handle).trustedHosts()) {
        nlohmann::json allowed = nlohmann::json::array();
        for (const Feature sensor : {Feature::Microphone, Feature::Camera}) {
            const Choice& choice = peer.choices[index(sensor)];
            if (choice.allowed || choice.wanted == true) allowed.push_back(toString(sensor));
        }
        list.push_back({{"id", toHex(peer.id)}, {"name", peer.name}, {"allowed", allowed}});
    }
    return toBytes(env, list.dump());
}

// ---- Funções ----

void setFeature(JNIEnv* env, jclass, jlong handle, jstring name, jboolean on) {
    if (const auto feature = featureFromString(toName(env, name))) {
        engine(handle).setFeature(*feature, on == JNI_TRUE);
    }
}

void answerApproval(JNIEnv* env, jclass, jlong handle, jstring name, jboolean approved) {
    if (const auto feature = featureFromString(toName(env, name))) {
        engine(handle).answerApproval(*feature, approved == JNI_TRUE);
    }
}

void interrupted(JNIEnv* env, jclass, jlong handle, jstring name, jstring cause) {
    const auto feature = featureFromString(toName(env, name));
    const auto reason = reasonFromString(toName(env, cause));
    if (feature && reason) engine(handle).interrupted(*feature, *reason);
}

void stopSharing(JNIEnv*, jclass, jlong handle) {
    engine(handle).stopSharing();
}

void setCameraPreference(JNIEnv*, jclass, jlong handle, jboolean front, jint maxHeight) {
    engine(handle).setCameraPreference({front == JNI_TRUE, maxHeight});
}

void setProfile(JNIEnv* env, jclass, jlong handle, jstring name) {
    if (const auto profile = qualityProfileFromString(toName(env, name))) {
        engine(handle).setProfile(*profile);
    }
}

// ---- Situação do aparelho ----

void setDisplayName(JNIEnv* env, jclass, jlong handle, jbyteArray name) {
    engine(handle).setDisplayName(toText(env, name));
}

// `values`: painel (l, a), dpi, Hz, toques, decodificador (l, a, fps, hw), codificador (idem),
// câmera frontal, câmera traseira, microfone.
void setCapabilities(JNIEnv* env, jclass, jlong handle, jintArray values) {
    std::array<jint, 16> v{};
    if (env->GetArrayLength(values) != static_cast<jsize>(v.size())) return;
    env->GetIntArrayRegion(values, 0, static_cast<jsize>(v.size()), v.data());
    msg::DeviceCapabilities capabilities;
    capabilities.panel = {v[0], v[1]};
    capabilities.densityDpi = v[2];
    capabilities.refreshHz = v[3];
    capabilities.maxTouches = v[4];
    capabilities.decoder = {{v[5], v[6]}, v[7], v[8] != 0};
    capabilities.encoder = {{v[9], v[10]}, v[11], v[12] != 0};
    capabilities.frontCamera = v[13] != 0;
    capabilities.backCamera = v[14] != 0;
    capabilities.microphone = v[15] != 0;
    engine(handle).setCapabilities(capabilities);
}

void setForeground(JNIEnv*, jclass, jlong handle, jboolean foreground) {
    engine(handle).setForeground(foreground == JNI_TRUE);
}

void setPanel(JNIEnv*, jclass, jlong handle, jint width, jint height, jint density) {
    engine(handle).setPanel({width, height}, density);
    engine(handle).setView({width, height});
}

void setThermal(JNIEnv*, jclass, jlong handle, jint status) {
    engine(handle).setThermal(status);
}

// ---- Tela e toque ----

void setDecoder(JNIEnv* env, jclass, jlong handle, jstring name) {
    bridge(handle).screen().setDecoder(toName(env, name));
}

void setRefreshRate(JNIEnv*, jclass, jlong handle, jfloat hz) {
    bridge(handle).screen().setRefreshRate(hz);
}

void setSurface(JNIEnv* env, jclass, jlong handle, jobject surface) {
    bridge(handle).screen().setWindow(
        WindowRef(surface != nullptr ? ANativeWindow_fromSurface(env, surface) : nullptr));
}

// `positions` alterna x e y, em pixels da área da imagem.
void touch(JNIEnv* env, jclass, jlong handle, jint phase, jintArray ids, jfloatArray positions,
           jint count) {
    if (phase < 0 || phase > static_cast<jint>(TouchPhase::Cancel) || count <= 0 ||
        count > env->GetArrayLength(ids) || count * 2 > env->GetArrayLength(positions)) {
        return;
    }
    const auto size = static_cast<std::size_t>(count);
    std::vector<jint> pointers(size);
    std::vector<jfloat> points(size * 2);
    env->GetIntArrayRegion(ids, 0, count, pointers.data());
    env->GetFloatArrayRegion(positions, 0, count * 2, points.data());
    std::vector<TouchSample> samples(size);
    for (std::size_t i = 0; i < size; ++i) {
        samples[i] = {pointers[i],
                      static_cast<TouchPhase>(phase),
                      {static_cast<double>(points[i * 2]), static_cast<double>(points[i * 2 + 1])}};
    }
    engine(handle).touch(std::move(samples));
}

void cancelTouch(JNIEnv*, jclass, jlong handle) {
    engine(handle).cancelTouch();
}

// ---- Som e câmera ----

void setVolume(JNIEnv*, jclass, jlong handle, jfloat volume) {
    bridge(handle).audio().setVolume(volume);
}

void setPlaybackPaused(JNIEnv*, jclass, jlong handle, jboolean paused) {
    bridge(handle).audio().setPaused(paused == JNI_TRUE);
}

void setCameraRotation(JNIEnv*, jclass, jlong handle, jint degrees) {
    engine(handle).setCameraRotation(degrees);
}

void sendCamera(JNIEnv* env, jclass, jlong handle, jint epoch, jobject buffer, jint offset,
                jint size, jlong capturedUs, jboolean keyframe, jboolean parameters) {
    const auto* data = static_cast<const std::uint8_t*>(env->GetDirectBufferAddress(buffer));
    const jlong capacity = env->GetDirectBufferCapacity(buffer);
    if (data == nullptr || offset < 0 || size <= 0 || jlong{offset} + size > capacity) return;
    bridge(handle).sendCamera(static_cast<std::uint32_t>(epoch),
                              {data + offset, static_cast<std::size_t>(size)}, Micros{capturedUs},
                              keyframe == JNI_TRUE, parameters == JNI_TRUE);
}

template <class F>
JNINativeMethod entry(const char* name, const char* signature, F* function) {
    return {name, signature, reinterpret_cast<void*>(function)};
}

} // namespace

extern "C" JNIEXPORT jint JNICALL JNI_OnLoad(JavaVM* vm, void* /*reserved*/) {
    setVm(vm);
    log::setSink(&writeLog);
    JNIEnv* env = nullptr;
    if (vm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6) != JNI_OK) return JNI_ERR;
    const jclass type = env->FindClass(kEngineClass);
    if (type == nullptr) return JNI_ERR;

    const std::array methods{
        entry("newIdentity", "()[B", &newIdentity),
        entry("create", "(Lbr/multidisplay/android/core/EngineListener;[B[B[B)J", &create),
        entry("destroy", "(J)V", &destroy),
        entry("setVerbose", "(Z)V", &setVerbose),
        entry("connectAddress", "(J[BZ)Z", &connectAddress),
        entry("connectInvite", "(J[B)Z", &connectInvite),
        entry("isInvite", "([B)Z", &isInvite),
        entry("connectUsb", "(JIZ)V", &connectUsb),
        entry("standBy", "(J[B)V", &standBy),
        entry("disconnect", "(J)V", &disconnect),
        entry("answerPairing", "(JZ)V", &answerPairing),
        entry("forget", "(JLjava/lang/String;)V", &forget),
        entry("askAgain", "(JLjava/lang/String;)V", &askAgain),
        entry("trustedHosts", "(J)[B", &trustedHosts),
        entry("setFeature", "(JLjava/lang/String;Z)V", &setFeature),
        entry("answerApproval", "(JLjava/lang/String;Z)V", &answerApproval),
        entry("interrupted", "(JLjava/lang/String;Ljava/lang/String;)V", &interrupted),
        entry("stopSharing", "(J)V", &stopSharing),
        entry("setCameraPreference", "(JZI)V", &setCameraPreference),
        entry("setProfile", "(JLjava/lang/String;)V", &setProfile),
        entry("setDisplayName", "(J[B)V", &setDisplayName),
        entry("setCapabilities", "(J[I)V", &setCapabilities),
        entry("setForeground", "(JZ)V", &setForeground),
        entry("setPanel", "(JIII)V", &setPanel),
        entry("setThermal", "(JI)V", &setThermal),
        entry("setDecoder", "(JLjava/lang/String;)V", &setDecoder),
        entry("setRefreshRate", "(JF)V", &setRefreshRate),
        entry("setSurface", "(JLandroid/view/Surface;)V", &setSurface),
        entry("touch", "(JI[I[FI)V", &touch),
        entry("cancelTouch", "(J)V", &cancelTouch),
        entry("setVolume", "(JF)V", &setVolume),
        entry("setPlaybackPaused", "(JZ)V", &setPlaybackPaused),
        entry("setCameraRotation", "(JI)V", &setCameraRotation),
        entry("sendCamera", "(JILjava/nio/ByteBuffer;IIJZZ)V", &sendCamera),
    };
    if (env->RegisterNatives(type, methods.data(), static_cast<jint>(methods.size())) != JNI_OK) {
        return JNI_ERR;
    }
    env->DeleteLocalRef(type);
    return JNI_VERSION_1_6;
}
