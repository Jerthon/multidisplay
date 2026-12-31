#!/bin/bash
# Gera o pacote na versão atual e na seguinte e confere, em um sistema limpo, a instalação, a
# atualização e a remoção. Precisa do preset release compilado e de internet para as dependências.
# Exemplo: tools/package-test.sh
# Ajustes: MD_DESKTOP=ubuntu gera e confere o DEB; windows, o instalador do Windows, no Wine; os demais,
#          o RPM. MD_BUILD (release, ou windows).
set -euo pipefail
raiz=$(cd "$(dirname "$0")/.." && pwd)
compilacao=release ensaio=lifecycle.sh
case ${MD_DESKTOP:-kde} in
ubuntu) formato=deb imagem=docker.io/library/ubuntu:26.04 ;;
windows)
    formato=exe imagem=localhost/multidisplay-windows:44
    compilacao=windows ensaio=lifecycle-windows.sh
    ;;
*) formato=rpm imagem=registry.fedoraproject.org/fedora:44 ;;
esac
compilado=build/${MD_BUILD:-$compilacao}
pacotes=build/pacotes/$formato
baixados=${MD_CACHE_DIR:-${XDG_CACHE_HOME:-$HOME/.cache}/multidisplay-dev}/pacotes/$formato

# Sem recompilar, uma mudança recente ficaria de fora do pacote sem aviso.
"$raiz/tools/dev.sh" cmake --build "$compilado"
rm -rf "${raiz:?}/$pacotes"
mkdir -p "$baixados"
gerar() {
    "$raiz/tools/dev.sh" cpack --config "$compilado/CPackConfig.cmake" -B "$pacotes/$1" "${@:2}"
}
gerar atual
if [ $formato = exe ]; then
    gerar seguinte -D CPACK_PACKAGE_VERSION=99.0.0
else
    gerar seguinte -D CPACK_RPM_PACKAGE_RELEASE=2 -D CPACK_DEBIAN_PACKAGE_RELEASE=2
fi

# O sistema é sempre novo; só o que ele baixa é reaproveitado. Mesmos cuidados de tools/dev.sh:
# prioridade mínima e, fora da esteira, teto de memória sem swap.
teto=(--cpu-shares 128 --memory 3g --memory-swap 3g --pids-limit 1024 --oom-score-adj 900)
[ -n "${CI:-}" ] && teto=()
exec nice -n 19 ionice -c 3 podman run --rm --init --security-opt label=disable "${teto[@]}" \
    -v "$raiz/$pacotes:/pacotes:ro" -v "$baixados:/baixados" -v "$raiz/tests/packaging:/ensaio:ro" \
    "$imagem" bash "/ensaio/$ensaio"
