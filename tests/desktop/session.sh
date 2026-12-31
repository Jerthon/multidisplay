#!/bin/bash
# Prepara, dentro da área de trabalho isolada, um barramento de sistema simulado e um cofre de senhas de
# verdade, e roda o ensaio pedido. Chamado por tools/desktop-suite.sh.
set -u
[ -e /run/.containerenv ] || { echo "Rode com tools/desktop-suite.sh, que isola a área de trabalho." >&2; exit 2; }
compilado=/src/build/${MD_BUILD:-dev}
export PATH=$compilado/tests/desktop:$compilado/host/agent:$PATH
excecoes=/src/tests/desktop/lsan.supp
# O Ubuntu entrega o plugin do PipeWire sem os nomes das funções, e o módulo de tempo real, já descarregado
# na hora da conferência, nem o próprio nome deixa. Só lá as exceções valem para eles inteiros.
if grep -q '^ID=ubuntu' /etc/os-release; then
    excecoes=/tmp/lsan.supp
    { cat /src/tests/desktop/lsan.supp && printf 'leak:%s\n' libgstpipewire.so '<unknown module>'; } >"$excecoes"
fi
export LSAN_OPTIONS=suppressions=$excecoes

. /src/tests/desktop/system_bus.sh
echo -n ensaio | gnome-keyring-daemon --unlock --components=secrets >/dev/null 2>&1

case $1 in
*.py) python3 "/src/tests/desktop/$1" "$compilado" ;;
*) "$@" ;;
esac
resultado=$?
# O registro do agente só interessa quando algo falha.
if ((resultado != 0)); then
    for registro in /tmp/agent.log /tmp/ui.log /tmp/consentimento.log /tmp/desktop.log; do
        [ -s "$registro" ] && echo "--- $registro" && tail -n 40 "$registro"
    done
fi
exit "$resultado"
