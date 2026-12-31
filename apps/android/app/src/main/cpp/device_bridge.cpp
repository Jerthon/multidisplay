// Repassa ao Kotlin o que o motor decide. Cada retorno prende a própria thread à JVM.
#include "device_bridge.hpp"

#include <utility>

#include "md/core/log.hpp"
#include "md/media/h264.hpp"

namespace md::android {

DeviceBridge::DeviceBridge(JNIEnv* env, jobject listener, Identity identity, std::string name,
                           std::string trusted)
    : listener_(env, listener) {
    const jclass type = env->GetObjectClass(listener);
    methods_.state = env->GetMethodID(type, "onState", "([B)V");
    methods_.picture = env->GetMethodID(type, "onPicture", "(I)V");
    methods_.cameraPlan = env->GetMethodID(type, "onCameraPlan", "(IIIIIZ)V");
    methods_.cameraClosed = env->GetMethodID(type, "onCameraClosed", "()V");
    methods_.cameraKeyframe = env->GetMethodID(type, "onCameraKeyframe", "()V");
    methods_.audio = env->GetMethodID(type, "onAudio", "(ZZ)V");
    methods_.microphoneOpened = env->GetMethodID(type, "onMicrophoneOpened", "(I)V");
    methods_.saveTrusted = env->GetMethodID(type, "saveTrusted", "([B)Z");
    env->DeleteLocalRef(type);

    ScreenPlayer::Hooks hooks;
    hooks.picture = [this](Picture picture) {
        notify(methods_.picture, "onPicture", static_cast<jint>(picture));
    };
    hooks.presented = [this](std::uint64_t captureUs, Micros presented) {
        engine_->framePresented(captureUs, presented);
    };
    hooks.keyframeNeeded = [this] { engine_->requestScreenKeyframe(); };
    screen_ = std::make_unique<ScreenPlayer>(std::move(hooks));
    DeviceEngine::Config config{
        std::move(identity), std::move(name), std::move(trusted), [this](const std::string& json) {
            JNIEnv* const jni = attachedEnv();
            const jbyteArray bytes = toBytes(jni, json);
            const bool saved =
                jni->CallBooleanMethod(listener_.get(), methods_.saveTrusted, bytes) == JNI_TRUE;
            jni->DeleteLocalRef(bytes);
            return !clearException(jni, "saveTrusted") && saved;
        }};
    // make_unique não enxerga a base privada DevicePlatform.
    engine_.reset(new DeviceEngine(std::move(config), *this));
    audio_ = std::make_unique<AudioDevices>(
        engine_->playback(), engine_->microphone(),
        AudioDevices::Hooks{
            [this](std::int32_t session) {
                notify(methods_.microphoneOpened, "onMicrophoneOpened", static_cast<jint>(session));
            },
            [this] { engine_->interrupted(Feature::Microphone, Reason::SensorBusy); },
            [this] { engine_->interrupted(Feature::Playback, Reason::Internal); }});
}

DeviceBridge::~DeviceBridge() {
    // Primeiro param as threads de mídia, que usam o motor; o motor ainda avisa a plataforma ao
    // encerrar a sessão, e por isso os objetos só são destruídos depois dele.
    audio_->shutdown();
    screen_->setWindow(nullptr);
    engine_.reset();
}

template <class... Args>
void DeviceBridge::notify(jmethodID method, const char* where, Args... args) {
    JNIEnv* const env = attachedEnv();
    env->CallVoidMethod(listener_.get(), method, args...);
    clearException(env, where);
}

void DeviceBridge::sendCamera(std::uint32_t epoch, BytesView data, Micros captured, bool keyframe,
                              bool parameters) {
    if (parameters) {
        cameraParameters_.assign(data.begin(), data.end());
        return;
    }
    Bytes frame;
    // Quem começa a receber pelo meio precisa dos parâmetros em todo quadro de referência.
    const bool complete = !keyframe || h264::startsSequence(data);
    frame.reserve(data.size() + (complete ? 0 : cameraParameters_.size()));
    if (!complete) frame = cameraParameters_;
    frame.insert(frame.end(), data.begin(), data.end());
    (void)engine_->sendCameraFrame(epoch, std::move(frame), captured, keyframe);
}

void DeviceBridge::snapshotChanged(const DeviceSnapshot& snapshot) {
    JNIEnv* const env = attachedEnv();
    const jbyteArray json = toBytes(env, toJson(snapshot));
    env->CallVoidMethod(listener_.get(), methods_.state, json);
    env->DeleteLocalRef(json);
    clearException(env, "onState");
}

void DeviceBridge::screenConfigured(const msg::ScreenConfig& config) {
    screen_->configure(config);
}

void DeviceBridge::screenFrame(Message&& frame) {
    screen_->push(std::move(frame));
}

void DeviceBridge::screenStopped() {
    screen_->stop();
}

void DeviceBridge::cameraPlanned(const std::optional<CameraPlan>& plan) {
    if (!plan) {
        notify(methods_.cameraClosed, "onCameraClosed");
        return;
    }
    notify(methods_.cameraPlan, "onCameraPlan", static_cast<jint>(plan->epoch),
           static_cast<jint>(plan->video.width), static_cast<jint>(plan->video.height),
           static_cast<jint>(plan->fps), static_cast<jint>(plan->bitrate),
           static_cast<jboolean>(plan->front));
}

void DeviceBridge::cameraKeyframeNeeded() {
    notify(methods_.cameraKeyframe, "onCameraKeyframe");
}

void DeviceBridge::audioPlanned(bool playback, bool microphone) {
    audio_->apply(playback, microphone);
    notify(methods_.audio, "onAudio", static_cast<jboolean>(playback),
           static_cast<jboolean>(microphone));
}

} // namespace md::android
