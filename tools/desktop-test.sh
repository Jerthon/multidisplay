#!/bin/bash
# Roda um comando em uma área de trabalho isolada e descartável. A de verdade não participa.
# Exemplo: tools/desktop-test.sh build/dev/tests/desktop/desktop_probe
# Ajustes: MD_DESKTOP (kde, gnome ou ubuntu, que é o GNOME do Ubuntu LTS) e MD_TIMEOUT (60 segundos).
set -euo pipefail
raiz=$(cd "$(dirname "$0")/.." && pwd)
export MD_DESKTOP=${MD_DESKTOP:-kde}
case $MD_DESKTOP in
kde) sessao=kde ;;
gnome | ubuntu) sessao=gnome ;;
*) echo "MD_DESKTOP aceita kde, gnome ou ubuntu" >&2 && exit 1 ;;
esac

# Sem placa de vídeo, o KWin desenha por /dev/udmabuf. O Linux só dá acesso a quem está usando o
# computador: com a tela bloqueada ou outra sessão na frente, o ensaio falharia sem explicar.
if [ "$MD_DESKTOP" = kde ] && [ ! -r /dev/udmabuf ]; then
    echo "Sem acesso a /dev/udmabuf. Desbloqueie a sua sessão gráfica e tente de novo." >&2
    exit 1
fi
exec "$raiz/tools/dev.sh" timeout "${MD_TIMEOUT:-60}" "/src/tools/container/$sessao-session.sh" "$*"
