#!/bin/bash
# Análise estática do C++ com as regras de .clang-tidy. Termina com erro se houver algum achado.
# Exemplo: tools/tidy.sh                    tudo
#          tools/tidy.sh transport core     só estas pastas
# Ajuste: MD_BUILD (dev), a compilação já pronta que diz como cada arquivo é compilado.
set -euo pipefail

raiz=$(cd "$(dirname "$0")/.." && pwd)
pastas=("$@")
((${#pastas[@]})) || pastas=(core media transport device host platform tests)
filtro="^/src/($(IFS='|' && echo "${pastas[*]}"))/"

exec "$raiz/tools/dev.sh" bash -c '
[ -f "build/$1/compile_commands.json" ] || { echo "Compile antes o preset $1" >&2; exit 1; }
exec run-clang-tidy -quiet -hide-progress -p "build/$1" -j "$CMAKE_BUILD_PARALLEL_LEVEL" \
    -extra-arg=-Wno-unknown-warning-option "$2"
' tidy "${MD_BUILD:-dev}" "$filtro"
