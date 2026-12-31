// Apoio à fronteira com a JVM: ligação de threads, referências e conversão de textos.
#pragma once

#include <memory>
#include <string>
#include <string_view>

#include <jni.h>

#include "md/core/bytes.hpp"

namespace md::android {

void setVm(JavaVM* vm);
// Ambiente da thread atual, ligando-a à JVM se preciso. A ligação se desfaz com a thread.
[[nodiscard]] JNIEnv* attachedEnv();

// Referência global com liberação automática.
class GlobalRef {
  public:
    GlobalRef(JNIEnv* env, jobject object) : object_(env->NewGlobalRef(object)) {}
    ~GlobalRef() { attachedEnv()->DeleteGlobalRef(object_); }
    GlobalRef(const GlobalRef&) = delete;
    GlobalRef& operator=(const GlobalRef&) = delete;
    [[nodiscard]] jobject get() const { return object_; }

  private:
    jobject object_;
};

// Textos atravessam como UTF-8 em vetores de bytes: as funções de String da JNI usam uma variante
// que não representa todos os caracteres, e uma String com segredo não pode ser apagada.
[[nodiscard]] std::string toText(JNIEnv* env, jbyteArray bytes);
[[nodiscard]] jbyteArray toBytes(JNIEnv* env, std::string_view text);
// Nomes internos do protocolo, sempre ASCII.
[[nodiscard]] std::string toName(JNIEnv* env, jstring name);

// Registra e descarta uma exceção lançada pelo Kotlin. Verdadeiro se havia uma.
bool clearException(JNIEnv* env, const char* where);

} // namespace md::android
