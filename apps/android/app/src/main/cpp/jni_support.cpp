#include "jni_support.hpp"

#include "md/core/log.hpp"

namespace md::android {
namespace {

JavaVM* g_vm = nullptr;

// Desliga a thread da JVM quando ela termina. Sem isso, o Android encerra o processo.
struct Attachment {
    bool attached = false;
    ~Attachment() {
        if (attached) g_vm->DetachCurrentThread();
    }
};

} // namespace

void setVm(JavaVM* vm) {
    g_vm = vm;
}

JNIEnv* attachedEnv() {
    JNIEnv* env = nullptr;
    if (g_vm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6) == JNI_OK) return env;
    thread_local Attachment attachment;
    attachment.attached = g_vm->AttachCurrentThread(&env, nullptr) == JNI_OK;
    return env;
}

std::string toText(JNIEnv* env, jbyteArray bytes) {
    std::string text(static_cast<std::size_t>(env->GetArrayLength(bytes)), '\0');
    env->GetByteArrayRegion(bytes, 0, static_cast<jsize>(text.size()),
                            reinterpret_cast<jbyte*>(text.data()));
    return text;
}

jbyteArray toBytes(JNIEnv* env, std::string_view text) {
    const jbyteArray bytes = env->NewByteArray(static_cast<jsize>(text.size()));
    if (bytes != nullptr) {
        env->SetByteArrayRegion(bytes, 0, static_cast<jsize>(text.size()),
                                reinterpret_cast<const jbyte*>(text.data()));
    }
    return bytes;
}

std::string toName(JNIEnv* env, jstring name) {
    const char* chars = env->GetStringUTFChars(name, nullptr);
    if (chars == nullptr) return {};
    std::string text(chars);
    env->ReleaseStringUTFChars(name, chars);
    return text;
}

bool clearException(JNIEnv* env, const char* where) {
    if (!env->ExceptionCheck()) return false;
    log::error("ponte", "exceção em {}", where);
    env->ExceptionDescribe();
    env->ExceptionClear();
    return true;
}

} // namespace md::android
