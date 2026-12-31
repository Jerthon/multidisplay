#!/bin/bash
# Roda os ensaios que precisam de uma área de trabalho, cada um em uma sessão nova e isolada.
# Exemplo: tools/desktop-suite.sh                    todos
#          tools/desktop-suite.sh session_probe      só um
# Ajustes: MD_DESKTOP (kde, gnome ou ubuntu) e MD_BUILD (dev).
set -uo pipefail
raiz=$(cd "$(dirname "$0")/.." && pwd)
ensaios=("$@")
if ((${#ensaios[@]} == 0)); then
    ensaios=(system_probe devices_probe desktop_probe session_probe several_probe stall_probe
             agent_e2e.py several_e2e.py lock_e2e.py ui_e2e.py)
    # Só o KWin fica à espera de um dedo perdido.
    [ "${MD_DESKTOP:-kde}" = kde ] && ensaios+=(title_probe)
fi

falhas=()
for ensaio in "${ensaios[@]}"; do
    echo "== $ensaio"
    bloqueio='' memoria=3g
    [ "$ensaio" = lock_e2e.py ] && bloqueio="-e MD_LOCKER=1"
    # Dois aparelhos com as verificações de memória do preset dev passam do teto comum.
    [[ $ensaio = several_* ]] && memoria=4500m
    # O cofre de senhas exige memória travada, que o container só permite com estas capacidades.
    MD_TIMEOUT=${MD_TIMEOUT:-300} MD_MEMORY=${MD_MEMORY:-$memoria} \
        MD_PODMAN_ARGS="--cap-add IPC_LOCK,SETPCAP -e MD_BUILD=${MD_BUILD:-dev} $bloqueio ${MD_PODMAN_ARGS:-}" \
        "$raiz/tools/desktop-test.sh" /src/tests/desktop/session.sh "$ensaio" || falhas+=("$ensaio")
done
((${#falhas[@]} == 0)) && echo "Todos os ensaios passaram." && exit 0
echo "Falharam: ${falhas[*]}" >&2
exit 1
