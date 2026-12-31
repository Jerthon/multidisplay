#!/bin/bash
# Ensaia o aplicativo Android contra o agente do computador, os dois dentro de um container sem
# acesso a nenhuma rede. Usa um aparelho virtual próprio; os que a pessoa já tem não participam.
# Exemplo: tools/emulator-test.sh                       roda o ensaio completo
#          MD_ANTIGO=1 tools/emulator-test.sh           a versão para aparelhos antigos, no Android 5.1
#          tools/emulator-test.sh sleep infinity        deixa o ambiente no ar para investigar
# Ajustes: MD_DESKTOP (kde ou gnome), MD_BUILD (ensaio), MD_CPUS (4), MD_MEMORY (5g), MD_TIMEOUT (900),
#          MD_IMAGEM (pasta da imagem do Android, padrão a do SDK) e MD_APK (o pacote, a partir de
#          apps/android/app/build; o padrão é o de ensaio).
set -euo pipefail

raiz=$(cd "$(dirname "$0")/.." && pwd)
sdk=${ANDROID_HOME:-$HOME/Android/Sdk}
cache=${MD_CACHE_DIR:-${XDG_CACHE_HOME:-$HOME/.cache}/multidisplay-dev}/avd
[ -x "$sdk/emulator/emulator" ] || { echo "Emulador do Android não encontrado em $sdk" >&2; exit 1; }
[ -w /dev/kvm ] || { echo "O emulador precisa de acesso a /dev/kvm" >&2; exit 1; }
nivel=$([ -n "${MD_ANTIGO:-}" ] && echo 22 || echo 36)
imagem=${MD_IMAGEM:-$sdk/system-images/android-$nivel/default/x86_64}
[ -f "$imagem/system.img" ] || { echo "Falta a imagem system-images;android-$nivel;default;x86_64 do SDK" >&2; exit 1; }

# O emulador reserva a própria memória e ainda há uma sessão gráfica inteira ao lado dele.
livre_gb=$(awk '/MemAvailable/ {print int($2 / 1048576)}' /proc/meminfo)
if ((livre_gb < 7)); then
    echo "Só há ${livre_gb} GB livres; o ensaio precisa de 7 GB para não prejudicar o computador." >&2
    exit 1
fi

# O aparelho virtual não pode ser aberto duas vezes. A trava some junto com o container.
mkdir -p "$cache"
exec 9>"$cache/em-uso"
flock -n 9 || { echo "Já há um ensaio com o aparelho virtual em andamento." >&2; exit 1; }
roteiro=$([ -n "${MD_ANTIGO:-}" ] && echo old_android_e2e || echo emulator_e2e)
apk=${MD_APK:-${MD_ANTIGO:+antigo/}outputs/apk/debug/app-debug.apk}
[ $# -gt 0 ] || set -- python3 "/src/tests/android/$roteiro.py"
opcoes="--network none --device /dev/kvm --device /dev/net/tun --cap-add NET_ADMIN,NET_RAW,IPC_LOCK,SETPCAP"
opcoes+=" -v $sdk:$sdk:ro -e ANDROID_HOME=$sdk -v $cache:/avd -e ANDROID_AVD_HOME=/avd"
opcoes+=" -v $imagem:/imagem:ro -e MD_IMAGEM=/imagem -e MD_ANTIGO=${MD_ANTIGO:-}"
opcoes+=" -e MD_BUILD=${MD_BUILD:-ensaio} -e MD_APK=$apk ${MD_PODMAN_ARGS:-}"
MD_CPUS=${MD_CPUS:-4} MD_MEMORY=${MD_MEMORY:-5g} MD_TIMEOUT=${MD_TIMEOUT:-900} MD_PODMAN_ARGS=$opcoes \
    exec "$raiz/tools/desktop-test.sh" /src/tests/android/session.sh "$@"
