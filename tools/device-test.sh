#!/bin/bash
# Ensaia o aplicativo em um aparelho de verdade, ligado pelo adb, que faz o papel do cabo. O agente roda
# em uma área de trabalho isolada: nem o USB nem a rede do computador entram nela.
# Exemplo: tools/device-test.sh <número de série, como em `adb devices`>
# Antes: `tools/dev.sh cmake --build build/ensaio`,
#        `tools/android.sh :app:assembleDebug :app:assembleDebugAndroidTest`
#        e o aparelho desbloqueado na sua frente: é nele que se confirma o número.
# Ajustes: MD_ANTIGO=1 (versão para aparelhos antigos), MD_CAMERA=1 (também a câmera, que só é medida:
#          nenhuma imagem é mostrada nem guardada), MD_SECONDS (60), MD_DESKTOP (gnome), MD_BUILD
#          (ensaio) e MD_TIMEOUT.
set -euo pipefail

raiz=$(cd "$(dirname "$0")/.." && pwd)
serie=${1:?informe o número de série do aparelho}
adb=${ANDROID_HOME:-$HOME/Android/Sdk}/platform-tools/adb
pacotes=$raiz/apps/android/app/build/${MD_ANTIGO:+antigo/}outputs/apk
segundos=${MD_SECONDS:-60}
aplicativo=br.multidisplay.android.ensaio
no_aparelho() { "$adb" -s "$serie" "$@" </dev/null; }

# No fim, o pacote de ensaio é removido. Um que já estivesse lá levaria junto os pareamentos da pessoa.
if no_aparelho shell pm list packages "$aplicativo" | grep -q "$aplicativo"; then
    echo "O aparelho já tem $aplicativo. Desinstale-o antes, se puder perder os pareamentos dele." >&2
    exit 1
fi

pasta=$(mktemp -d "${XDG_RUNTIME_DIR:-/tmp}/multidisplay-ensaio.XXXXXX")
encerrar() {
    no_aparelho forward --remove "localfilesystem:$pasta/cabo" || true
    no_aparelho uninstall "$aplicativo.test" >/dev/null || true
    no_aparelho uninstall "$aplicativo" >/dev/null || true
    rm -rf "$pasta"
}
trap encerrar EXIT

no_aparelho install -r "$pacotes/debug/app-debug.apk" >/dev/null
no_aparelho install -r "$pacotes/androidTest/debug/app-debug-androidTest.apk" >/dev/null
no_aparelho forward "localfilesystem:$pasta/cabo" localabstract:multidisplay-cabo >/dev/null
no_aparelho shell am instrument "$aplicativo.test/br.multidisplay.android.CableOverAdb" >/dev/null
sleep 5 # o aplicativo abre e passa a atender o cabo de ensaio

export MD_DESKTOP=${MD_DESKTOP:-gnome} MD_BUILD=${MD_BUILD:-ensaio}
export MD_TIMEOUT=${MD_TIMEOUT:-$((segundos * 2 + 240))} # com a câmera, são duas medidas
opcoes="-v $pasta:/cabo -e MD_ADB_CABLE=/cabo/cabo -e MD_SECONDS=$segundos ${MD_CAMERA:+-e MD_CAMERA=1}"
MD_PODMAN_ARGS="$opcoes ${MD_PODMAN_ARGS:-}" \
    "$raiz/tools/desktop-suite.sh" device_e2e.py
