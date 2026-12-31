#!/bin/bash
# Compila a OpenSSL estática para um sistema que não traz uma, a partir do pacote oficial conferido pela
# soma SHA-256. O CMake chama este script e lê da saída a pasta do resultado.
# Uso: build-openssl.sh <pasta de terceiros> <alvo> <versão mínima do sistema> [<NDK do Android>]
# Alvos: as arquiteturas do Android (arm64-v8a, armeabi-v7a e x86_64), windows-x86_64, macos-arm64,
#        macos-x86_64, ios-arm64, ios-simulator-arm64 e ios-simulator-x86_64.
set -euo pipefail

versao=3.5.10
soma=809c73022dfbda5dc7c6c6908cb838d59cbbace61c02f4e6b5cbf0b3c456ca03
raiz=$1 alvo=$2 minima=$3 ndk=${4:-}

mkdir -p "$raiz/downloads" "$raiz/openssl-$versao"
raiz=$(cd "$raiz" && pwd)
# Feita para um sistema mais novo, ela não carregaria em um aparelho antigo.
destino=$raiz/openssl-$versao/$alvo-$minima
echo "$destino"
[ -f "$destino/pronto" ] && exit 0

# Duas compilações podem ser configuradas ao mesmo tempo. O macOS não traz o flock, e lá é uma por vez.
travar() { if command -v flock >/dev/null; then flock "$1"; fi; }
# O traço no fim é para o sha256sum do macOS, que sem ele não lê a lista da entrada.
conferir() {
    if command -v sha256sum >/dev/null; then
        echo "$soma  $1" | sha256sum --check --status - 2>/dev/null
    else
        echo "$soma  $1" | shasum -a 256 --check --status - 2>/dev/null
    fi
}

exec 9>"$raiz/openssl-$versao/.$alvo-$minima.lock"
travar 9
[ -f "$destino/pronto" ] && exit 0

opcoes=()
menor=(-Os -fvisibility=hidden -ffunction-sections -fdata-sections)
case $alvo in
    arm64-v8a) opcoes=(android-arm64 "-D__ANDROID_API__=$minima" "${menor[@]}") ;;
    armeabi-v7a) opcoes=(android-arm "-D__ANDROID_API__=$minima" "${menor[@]}") ;;
    x86_64) opcoes=(android-x86_64 "-D__ANDROID_API__=$minima" "${menor[@]}") ;;
    windows-x86_64) opcoes=(mingw64 --cross-compile-prefix=x86_64-w64-mingw32-) ;;
    macos-arm64) opcoes=(darwin64-arm64-cc "-mmacosx-version-min=$minima" -fvisibility=hidden) ;;
    macos-x86_64) opcoes=(darwin64-x86_64-cc "-mmacosx-version-min=$minima" -fvisibility=hidden) ;;
    ios-arm64) opcoes=(ios64-xcrun "-mios-version-min=$minima" "${menor[@]}") ;;
    ios-simulator-*)
        opcoes=("iossimulator-${alvo##*-}-xcrun" "-mios-simulator-version-min=$minima" "${menor[@]}")
        ;;
    *) echo "alvo sem suporte: $alvo" >&2; exit 1 ;;
esac
if [ -n "$ndk" ]; then
    export ANDROID_NDK_ROOT=$ndk PATH=$ndk/toolchains/llvm/prebuilt/linux-x86_64/bin:$PATH
fi

# O pacote é um só, e cada alvo chega aqui com a própria trava.
pacote=$raiz/downloads/openssl-$versao.tar.gz
exec 8>"$raiz/downloads/.openssl.lock"
travar 8
if ! conferir "$pacote"; then
    curl --proto '=https' --tlsv1.2 -fsSL --retry 3 -o "$pacote.parcial" \
        "https://github.com/openssl/openssl/releases/download/openssl-$versao/openssl-$versao.tar.gz"
    conferir "$pacote.parcial" || {
        rm -f "$pacote.parcial"
        echo "a OpenSSL baixada não confere com a soma esperada" >&2
        exit 1
    }
    mv "$pacote.parcial" "$pacote"
fi
exec 8>&-

obra=$(mktemp -d "$raiz/openssl-$versao/.obra-$alvo-XXXXXX")
trap 'rm -rf "$obra"' EXIT
tar -xzf "$pacote" -C "$obra" --strip-components=1

cd "$obra"
# Fica só o que o TLS 1.3 e o DTLS-SRTP usam: menos código exposto e programas menores.
./Configure "${opcoes[@]}" --prefix="$destino" --libdir=lib \
    no-shared no-tests no-apps no-docs no-legacy no-engine no-comp no-dso no-module no-ui-console \
    no-ssl3 no-tls1 no-tls1_1 no-srp no-gost no-idea no-seed no-camellia no-aria no-bf no-cast \
    no-md4 no-mdc2 no-rc2 no-rc4 no-rc5 no-rmd160 no-whirlpool no-sm2 no-sm3 no-sm4 no-dsa \
    no-cms no-ts no-ct no-sctp no-quic >"$obra/configure.log" 2>&1 || {
    tail -20 "$obra/configure.log" >&2
    exit 1
}
make -s -j"${CMAKE_BUILD_PARALLEL_LEVEL:-2}" build_libs >"$obra/make.log" 2>&1 || {
    tail -40 "$obra/make.log" >&2
    exit 1
}
rm -rf "$destino"
make -s install_dev >>"$obra/make.log" 2>&1
touch "$destino/pronto"
