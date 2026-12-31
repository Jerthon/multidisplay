#!/bin/bash
# Compila e testa o aplicativo Android no container, com os mesmos limites de tools/dev.sh.
# Exemplo: tools/android.sh assembleDebug -Pmultidisplay.abis=x86_64
# Usa o SDK da máquina só para leitura (ANDROID_HOME, padrão ~/Android/Sdk). Para assinar o pacote de
# distribuição: MD_ANDROID_KEYSTORE e MD_ANDROID_KEYSTORE_PASSWORD (tools/android-key.sh cria os dois).
set -euo pipefail

raiz=$(cd "$(dirname "$0")/.." && pwd)
sdk=${ANDROID_HOME:-$HOME/Android/Sdk}
cache=${MD_CACHE_DIR:-${XDG_CACHE_HOME:-$HOME/.cache}/multidisplay-dev}/gradle
[ -d "$sdk/platforms" ] || { echo "SDK do Android não encontrado em $sdk" >&2; exit 1; }

# Aproveita, sem alterar, o que o Gradle da pessoa já baixou.
do_usuario=${GRADLE_USER_HOME:-$HOME/.gradle}
versao=$(sed -n 's|.*/\(gradle-[^/]*\)\.zip|\1|p' "$raiz/apps/android/gradle/wrapper/gradle-wrapper.properties")
mkdir -p "$cache/wrapper/dists"
if [ ! -d "$cache/wrapper/dists/$versao" ] && [ -d "$do_usuario/wrapper/dists/$versao" ]; then
    cp -a --reflink=auto "$do_usuario/wrapper/dists/$versao" "$cache/wrapper/dists/"
fi

# A chave de ensaio fica no cache: com uma nova a cada container, o Android recusaria atualizar o aplicativo.
montagens="-v $sdk:$sdk:ro -e ANDROID_HOME=$sdk -v $cache:/root/.gradle -e ANDROID_USER_HOME=/root/.gradle/android"
if [ -d "$do_usuario/caches/modules-2" ]; then
    montagens+=" -v $do_usuario/caches:/opt/gradle-cache:ro -e GRADLE_RO_DEP_CACHE=/opt/gradle-cache"
fi

# A senha segue pelo ambiente: na linha de comando, qualquer programa do computador a leria.
if [ -n "${MD_ANDROID_KEYSTORE:-}" ]; then
    montagens+=" -v $MD_ANDROID_KEYSTORE:/chave.jks:ro -e MD_ANDROID_KEYSTORE=/chave.jks -e MD_ANDROID_KEYSTORE_PASSWORD"
fi

# Um histórico para cada versão: com um só, compilar uma apaga o pacote pronto da outra.
historico=.gradle
[[ " $* " == *" -Pmultidisplay.antigo=true "* ]] && historico=.gradle/antigo

# O Gradle, o compilador do Kotlin e o do NDK dividem este teto.
livre_gb=$(awk '/MemAvailable/ {print int($2 / 1048576)}' /proc/meminfo)
memoria=${MD_MEMORY:-$((livre_gb >= 8 ? 4 : 3))g}
MD_MEMORY=$memoria MD_PODMAN_ARGS="$montagens -w /src/apps/android ${MD_PODMAN_ARGS:-}" \
    exec "$raiz/tools/dev.sh" ./gradlew --no-daemon --console=plain --project-cache-dir "$historico" "$@"
