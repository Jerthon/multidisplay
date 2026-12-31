#!/bin/bash
# Ataca com entrada hostil tudo o que vem de fora do processo, um formato de cada vez. O que cada
# rodada aprende fica em build/fuzz/corpus e serve de partida para a próxima.
# Exemplo: MD_FUZZ_SECONDS=300 tools/fuzz.sh fuzz_mux fuzz_rtp
set -euo pipefail

raiz=$(cd "$(dirname "$0")/.." && pwd)
alvos=("$@")
((${#alvos[@]})) || alvos=(fuzz_mux fuzz_messages fuzz_touch fuzz_rtp fuzz_audio fuzz_text)
segundos=${MD_FUZZ_SECONDS:-60}

# O teto de memória do libFuzzer fica abaixo do teto do container, para que um vazamento apareça
# como falha explicada, e não como processo encerrado.
exec "$raiz/tools/dev.sh" bash -c '
set -euo pipefail
segundos=$1
shift
[ -f build/fuzz/build.ninja ] || cmake --preset fuzz >/dev/null
cmake --build build/fuzz --target make_seeds "$@"
build/fuzz/tests/fuzz/make_seeds build/fuzz/amostras
export ASAN_OPTIONS=detect_stack_use_after_return=1 UBSAN_OPTIONS=print_stacktrace=1
for alvo in "$@"; do
    mkdir -p "build/fuzz/corpus/$alvo" build/fuzz/falhas
    echo "== $alvo: $segundos s"
    "build/fuzz/tests/fuzz/$alvo" -max_total_time="$segundos" -rss_limit_mb=1500 -timeout=5 \
        -max_len=65536 -print_final_stats=1 -artifact_prefix="build/fuzz/falhas/$alvo-" \
        "build/fuzz/corpus/$alvo" "build/fuzz/amostras/$alvo" 2>&1 |
        grep -vE "^#[0-9]+.*(NEW|REDUCE|RELOAD|pulse)|^INFO:"
done
' fuzz "$segundos" "${alvos[@]}"
