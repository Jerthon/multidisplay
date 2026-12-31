#!/bin/bash
# Compila o aplicativo de iPhone e iPad, monta o pacote e testa no simulador. Precisa de um Mac com o
# Xcode e o CMake. O pacote sai sem assinatura: quem o instala assina com a própria conta da Apple.
# Exemplo: tools/ios.sh             tudo
#          tools/ios.sh pacote      só build/ios/MultiDisplay-<versão>-ios.ipa
#          tools/ios.sh testes      só os testes, com as fotos das telas em build/ios/fotos
# Ajuste: MD_JOBS, quantas tarefas de compilação de uma vez (padrão, os núcleos do Mac).
set -euo pipefail

[ "$(uname)" = Darwin ] || { echo "O aplicativo de iPhone e iPad só é compilado em um Mac." >&2; exit 1; }
raiz=$(cd "$(dirname "$0")/.." && pwd)
obra=$raiz/build/ios
etapa=${1:-tudo}
CMAKE_BUILD_PARALLEL_LEVEL=${MD_JOBS:-$(sysctl -n hw.ncpu)}
export CMAKE_BUILD_PARALLEL_LEVEL

# Gera o projeto do Xcode em uma pasta, para o aparelho (iphoneos) ou para o simulador (iphonesimulator).
gerar() {
    local pasta=$1 sistema=$2
    shift 2
    cmake -S "$raiz/apps/ios" -B "$pasta" -G Xcode -DCMAKE_SYSTEM_NAME=iOS "-DCMAKE_OSX_SYSROOT=$sistema" "$@"
}

pacote() {
    local programa=$obra/aparelho/Release-iphoneos/MultiDisplay.app
    local montagem=$obra/montagem parte versao final
    gerar "$obra/aparelho" iphoneos
    cmake --build "$obra/aparelho" --target MultiDisplay --config Release -- -quiet CODE_SIGNING_ALLOWED=NO
    # A falta de um destes só apareceria com o aplicativo aberto.
    for parte in Assets.car licencas.txt montserrat_bold.otf; do
        [ -f "$programa/$parte" ] || { echo "O aplicativo saiu sem $parte." >&2; exit 1; }
    done
    versao=$(/usr/libexec/PlistBuddy -c 'Print :CFBundleShortVersionString' "$programa/Info.plist")
    final=$obra/MultiDisplay-$versao-ios.ipa
    rm -rf "$montagem" "$final"
    mkdir -p "$montagem/Payload"
    cp -R "$programa" "$montagem/Payload/"
    # Os nomes das funções só servem a quem depura, e são boa parte do tamanho.
    xcrun strip -rSTx "$montagem/Payload/MultiDisplay.app/MultiDisplay"
    (cd "$montagem" && zip -qry "$final" Payload)
    rm -rf "$montagem"
    echo "Pacote: $final"
}

# O que cada ensaio deixa no ar e precisa sair, mesmo que ele falhe no meio.
simulador='' computador=''
encerrar() {
    if [ -n "$computador" ]; then
        kill "$computador" 2>/dev/null || true
        wait "$computador" 2>/dev/null || true
        computador=''
    fi
    if [ -n "$simulador" ]; then
        xcrun simctl shutdown "$simulador" >/dev/null 2>&1 || true
        xcrun simctl delete "$simulador" || true
        simulador=''
    fi
}
trap encerrar EXIT

# Recém-ligado, o iOS passa minutos se arrumando: um toque chega a levar 11 s, a conexão vence o prazo e os avisos do
# próprio sistema aparecem por cima dos botões. O ensaio espera o Mac folgar três vezes seguidas, por até 10 min.
sossegar() {
    local folga seguidas=0 inicio=$SECONDS
    while [ "$seguidas" -lt 3 ] && [ $((SECONDS - inicio)) -lt 600 ]; do
        # A primeira medida do top é a média desde que o Mac ligou; vale a segunda.
        folga=$(top -l 2 -n 0 -s 10 | awk '/^CPU usage/ { livre = int($7) } END { print livre + 0 }')
        if [ "$folga" -ge 60 ]; then seguidas=$((seguidas + 1)); else seguidas=0; fi
    done
    echo "O Mac levou $((SECONDS - inicio)) s para sossegar, com $folga% do processador livre."
}

# Todos os testes em um simulador novo, que não encosta nos da pessoa, com o próprio computador de ensaio.
ensaiar() {
    local nome=$1 modelo=$2 aparencia=$3 relato=$obra/computador-$1.log sinal
    simulador=$(xcrun simctl create "MultiDisplay (ensaio)" "$modelo")
    # A arrumação da primeira vez que o aparelho liga não se repete na segunda.
    xcrun simctl bootstatus "$simulador" -b
    sossegar
    xcrun simctl shutdown "$simulador"
    xcrun simctl bootstatus "$simulador" -b
    xcrun simctl ui "$simulador" appearance "$aparencia"
    sossegar
    "$obra/computador/computador" >"$relato" 2>&1 &
    computador=$!
    rm -rf "$obra/$nome.xcresult"
    # O xcodebuild entrega aos testes, sem o prefixo, o que começa com TEST_RUNNER_.
    if ! TEST_RUNNER_MD_ENDERECO=127.0.0.1 TEST_RUNNER_MD_FOTOS=$obra/fotos/$nome- \
        xcodebuild test "${projeto[@]}" -destination "id=$simulador" -parallel-testing-enabled NO \
        -resultBundlePath "$obra/$nome.xcresult"; then
        echo "Os testes falharam no $modelo. O computador de ensaio contou:" >&2
        tail -30 "$relato" >&2
        xcrun simctl spawn "$simulador" log show --last 5m --info --style compact \
            --predicate 'process == "MultiDisplay"' >"$obra/aplicativo-$nome.log" 2>&1 || true
        exit 1
    fi
    encerrar
    # O que só o outro lado da conexão pode confirmar.
    for sinal in 'dedos: 1' 'dedos: 2' som; do
        grep -qxF "$sinal" "$relato" ||
            { echo "O computador de ensaio não recebeu \"$sinal\" do $modelo." >&2; exit 1; }
    done
    # Um Mac virtual pode não ter como decodificar o vídeo, e isso não é um defeito do aplicativo.
    grep -qxF imagem "$relato" || echo "aviso: o $modelo não mostrou a imagem do computador de ensaio" >&2
}

testes() {
    local baixados=()
    # O que o pacote já baixou serve também aqui.
    if [ -d "$obra/aparelho/_deps/opus-src" ]; then
        baixados=("-DFETCHCONTENT_SOURCE_DIR_LIBDATACHANNEL=$obra/aparelho/_deps/libdatachannel-src"
            "-DFETCHCONTENT_SOURCE_DIR_OPUS=$obra/aparelho/_deps/opus-src")
    fi
    # O bash do macOS é o 3.2, que recusa uma lista vazia escrita do jeito comum.
    cmake -S "$raiz/apps/ios/tests/computer" -B "$obra/computador" -DCMAKE_BUILD_TYPE=Release \
        ${baixados[@]+"${baixados[@]}"}
    cmake --build "$obra/computador" --target computador
    gerar "$obra/simulador" iphonesimulator ${baixados[@]+"${baixados[@]}"}
    projeto=(-project "$obra/simulador/MultiDisplayiOS.xcodeproj" -scheme MultiDisplay -configuration Release)
    xcodebuild build-for-testing "${projeto[@]}" -destination 'generic/platform=iOS Simulator' -quiet

    rm -rf "$obra/fotos"
    mkdir -p "$obra/fotos"
    ensaiar iphone 'iPhone 17' light
    ensaiar ipad 'iPad (A16)' dark
    echo "Fotos das telas: $obra/fotos"
}

case $etapa in
tudo)
    pacote
    testes
    ;;
pacote | testes) "$etapa" ;;
*) echo "Etapa desconhecida: $etapa" >&2; exit 1 ;;
esac
