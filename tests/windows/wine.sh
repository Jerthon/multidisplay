#!/bin/bash
# Prepara um Windows simulado (Wine) com tela e placa de som de mentira e roda um comando.
# Exemplo: MD_DESKTOP=windows tools/dev.sh tests/windows/wine.sh ctest --preset windows
set -euo pipefail
export WINEDEBUG=${WINEDEBUG:--all} WINEPREFIX=${WINEPREFIX:-/tmp/windows} WINEDLLOVERRIDES='mscoree,mshtml='
export WINEPATH='Z:\usr\x86_64-w64-mingw32\sys-root\mingw\bin;Z:\src\build\windows'
export DISPLAY=:9 XDG_RUNTIME_DIR=/tmp/sessao LIBGL_ALWAYS_SOFTWARE=1
mkdir -p "$WINEPREFIX" "$XDG_RUNTIME_DIR" && chmod 700 "$XDG_RUNTIME_DIR"
Xvfb "$DISPLAY" -screen 0 1920x1080x24 -nolisten tcp >/dev/null 2>&1 &

# Uma saída de som comum e um cabo virtual com o nome do que a pessoa instala no Windows.
cabo='device.description="VB-Audio\ Virtual\ Cable"'
pulseaudio -n --daemonize=yes --exit-idle-time=-1 -L module-native-protocol-unix \
    -L "module-null-sink sink_name=saida rate=48000 sink_properties=device.description=Alto-falantes" \
    -L "module-null-sink sink_name=cabo rate=48000 sink_properties=$cabo" \
    -L "module-remap-source source_name=voz master=cabo.monitor source_properties=$cabo" 2>/dev/null
pactl set-default-sink saida

# O Wine não repassa as opções do Qt: elas vão pelo registro. A primeira chamada também monta o Windows.
opcao() { wine reg add "$1" /v "$2" /d "$3" /f >/dev/null; }
wineserver -p
opcao 'HKCU\Software\Wine\Drivers' Audio pulse
opcao 'HKCU\Environment' QT_QPA_PLATFORM offscreen
opcao 'HKCU\Environment' QT_QUICK_BACKEND software
opcao 'HKCU\Environment' QT_FORCE_STDERR_LOGGING 1
opcao 'HKCU\Environment' QT_QPA_FONTDIR 'Z:\usr\share\fonts\google-noto-vf'

resultado=0
"$@" || resultado=$?
wineserver -k || true
exit $resultado
