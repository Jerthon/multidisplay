#!/bin/bash
# Compila o MultiDisplay para macOS, testa e gera build/macos/MultiDisplay-<versão>-macos.dmg, que serve aos dois
# processadores. Precisa de um Mac com a área de trabalho aberta: por alguns segundos, os testes criam telas e
# mexem no mouse. Os que dependem de permissão são pulados se o terminal não tiver as de Gravação de Tela e de
# Acessibilidade. Não instala nada: se faltar algo, diz o que é.
# Exemplo: QT_ROOT_DIR=~/Qt/6.11.3/macos tools/macos.sh
# Ajustes: QT_ROOT_DIR, a pasta do Qt (padrão, a do qtpaths6);
#          MD_JOBS, quantas tarefas de compilação de uma vez (padrão, os núcleos do Mac).
set -euo pipefail

[ "$(uname)" = Darwin ] || { echo "O MultiDisplay para macOS só é compilado em um Mac." >&2; exit 1; }
raiz=$(cd "$(dirname "$0")/.." && pwd)
cd "$raiz"
qt=${QT_ROOT_DIR:-$(qtpaths6 --query QT_INSTALL_PREFIX 2>/dev/null || true)}

faltas=''
falta() { faltas+="  $1"$'\n'; }
xcrun --sdk macosx --show-sdk-path >/dev/null 2>&1 || falta "as ferramentas do Xcode (xcode-select --install)"
for programa in cmake ninja ccache; do
    command -v "$programa" >/dev/null || falta "$programa (brew install $programa)"
done
nucleo=$qt/lib/QtCore.framework/Versions/A/QtCore
if [ ! -f "$nucleo" ]; then
    falta "o Qt para macOS, do instalador de qt.io, com a pasta dele em QT_ROOT_DIR"
elif ! lipo "$nucleo" -verify_arch arm64 x86_64; then
    falta "o Qt de qt.io, que serve aos dois processadores: o de $qt só serve a este"
fi
[ -z "$faltas" ] || { printf 'Falta instalar:\n%s' "$faltas" >&2; exit 1; }

CMAKE_PREFIX_PATH=$qt
CMAKE_BUILD_PARALLEL_LEVEL=${MD_JOBS:-$(sysctl -n hw.ncpu)}
export CMAKE_PREFIX_PATH CMAKE_BUILD_PARALLEL_LEVEL
versao=$(sed -nE 's/^ *VERSION ([0-9.]+)$/\1/p' CMakeLists.txt)

# Se a tela se apagasse durante a compilação, as que os testes criam nasceriam apagadas.
caffeinate -d -w $$ &

cmake --preset macos
cmake --build --preset macos -- -k 0 # todos os erros de uma vez
# Um teste que falha não esconde o que o pacote teria a mostrar.
falhas=0
ctest --preset macos || falhas=1
cpack --config build/macos/CPackConfig.cmake -B build/macos
tests/macos/package.sh "build/macos/MultiDisplay-$versao-macos.dmg" || falhas=1
[ $falhas -eq 0 ] || exit 1
echo "Pacote: $raiz/build/macos/MultiDisplay-$versao-macos.dmg"
