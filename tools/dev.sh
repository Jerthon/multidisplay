#!/bin/bash
# Roda um comando no container de desenvolvimento, com o projeto montado em /src.
# Exemplo: tools/dev.sh cmake --preset dev
# Ajustes: MD_CPUS (3) ou MD_CORES (como 8-10), MD_MEMORY (3g), MD_JOBS (conforme a memória livre) e
#          MD_DESKTOP (kde, gnome, ubuntu ou windows). Os dois primeiros ambientes usam o Fedora; ubuntu, o
#          Ubuntu LTS com GNOME; e windows compila para o Windows e testa no Wine.
set -euo pipefail

raiz=$(cd "$(dirname "$0")/.." && pwd)
cache=${MD_CACHE_DIR:-${XDG_CACHE_HOME:-$HOME/.cache}/multidisplay-dev}
mkdir -p "$cache/ccache"

# Cada imagem é montada só quando alguém precisa dela.
usar() {
    imagem=localhost/$1
    # O relato da montagem não se mistura com a saída do comando pedido.
    podman image exists "$imagem" ||
        podman build -t "$imagem" -f "$raiz/tools/container/$2" "$raiz/tools/container" >&2
}
case ${MD_DESKTOP:-kde} in
ubuntu) usar multidisplay-ubuntu:26.04 ubuntu.Containerfile ;;
gnome)
    usar multidisplay-dev:44 Containerfile
    usar multidisplay-gnome:44 gnome.Containerfile
    ;;
windows) usar multidisplay-windows:44 windows.Containerfile ;;
*) usar multidisplay-dev:44 Containerfile ;;
esac

# O rótulo SELinux é dispensado só neste container: o KWin de ensaio precisa de /dev/udmabuf e o
# diretório do projeto não deve ser remarcado.
opcoes=(--rm --init --security-opt label=disable -v "$raiz:/src" -v "$cache/ccache:/root/.cache/ccache" -w /src)
# Os celulares ligados a este computador não são dos ensaios, que só devem ver os simulados.
opcoes+=(--security-opt mask=/sys/bus/usb)
[ -r /dev/udmabuf ] && opcoes+=(--device /dev/udmabuf --group-add keep-groups)
[ -n "${MD_DEPS_LOCAL:-}" ] && opcoes+=(-v "$MD_DEPS_LOCAL:$MD_DEPS_LOCAL:ro")
[ -n "${MD_PODMAN_ARGS:-}" ] && read -r -a extras <<<"$MD_PODMAN_ARGS" && opcoes+=("${extras[@]}")
[ -t 0 ] && opcoes+=(-it)

# Teto de recursos: o computador precisa continuar utilizável durante a compilação. Sem swap, um
# excesso derruba só este container, que também é o primeiro alvo se faltar memória no sistema. As
# máquinas da esteira (CI) só fazem isto e são descartadas no fim: lá, o teto só atrapalharia.
if [ -z "${CI:-}" ]; then
    memoria=${MD_MEMORY:-3g}
    opcoes+=(--cpu-shares 128 --memory "$memoria" --memory-swap "$memoria" --pids-limit 1024
             --oom-score-adj 900)
fi

# O processador é limitado por núcleos, e não por cota: esgotada a cota, o Linux congela o container
# inteiro por dezenas de milissegundos, o que falsifica as medições de tempo e corta o som.
nucleos=$(nproc)
cpus=${MD_CPUS:-3}
((cpus > nucleos)) && cpus=$nucleos
# Dois containers ao mesmo tempo só não se atrapalham com núcleos diferentes.
conjunto=${MD_CORES:-$((nucleos - cpus))-$((nucleos - 1))}

# Uma tarefa de compilação para cada 2 GB livres, entre uma e quatro.
livre_gb=$(awk '/MemAvailable/ {print int($2 / 1048576)}' /proc/meminfo)
tarefas=$((livre_gb / 2))
((tarefas < 1)) && tarefas=1
((tarefas > 4)) && tarefas=4
opcoes+=(-e "CMAKE_BUILD_PARALLEL_LEVEL=${MD_JOBS:-$tarefas}" -e "CTEST_PARALLEL_LEVEL=${MD_JOBS:-$tarefas}")

exec nice -n 19 ionice -c 3 podman run "${opcoes[@]}" "$imagem" \
    taskset -c "$conjunto" "$@"
