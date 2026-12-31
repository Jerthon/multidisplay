#!/bin/bash
# Aplica o estilo do projeto ao C++. Com --conferir, só aponta o que está fora dele.
# Exemplo: tools/format.sh --conferir
set -euo pipefail
raiz=$(cd "$(dirname "$0")/.." && pwd)
acao=(-i)
[ "${1:-}" = --conferir ] && acao=(--dry-run --Werror)

cd "$raiz"
find core media transport device host platform tests apps/android/app/src apps/ios \
    \( -name '*.cpp' -o -name '*.hpp' \) -print0 | sort -z |
    xargs -0 "$raiz/tools/dev.sh" clang-format "${acao[@]}"
