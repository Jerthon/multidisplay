#!/bin/bash
# Confere o .dmg como a pessoa o usaria: copia o aplicativo para fora dele, abre a janela e a encerra. Precisa
# de um Mac com a área de trabalho aberta e de o MultiDisplay não estar em uso. Chamado por tools/macos.sh.
# Uso: package.sh <arquivo .dmg>
set -uo pipefail
raiz=$(cd "$(dirname "$0")/../.." && pwd)
. "$raiz/tests/packaging/conferir.sh"
imagem=$1
obra=$(mktemp -d) || exit 1
app=$obra/MultiDisplay.app
programas=$app/Contents/MacOS
avisos=$app/Contents/Resources/licencas.txt
janela=''

# Só o que este ensaio pôs no ar: antes de abrir a janela, ele confere que não havia outro agente.
encerrar() {
    if [ -n "$janela" ]; then
        kill "$janela" 2>/dev/null
        "$programas/multidisplayctl" encerrar >/dev/null 2>&1
    fi
    if [ -d "$obra/disco/MultiDisplay.app" ]; then hdiutil detach -force "$obra/disco"; fi
    rm -rf "$obra"
}
trap encerrar EXIT

copiar() {
    mkdir "$obra/disco"
    hdiutil attach -readonly -nobrowse -mountpoint "$obra/disco" "$imagem" || return
    [ "$(readlink "$obra/disco/Aplicativos")" = /Applications ] || { echo "falta o atalho para Aplicativos" && return 1; }
    ditto "$obra/disco/MultiDisplay.app" "$app" && hdiutil detach -force "$obra/disco"
}

completo() {
    local nome
    for nome in Info.plist Resources/{MultiDisplay.icns,licencas.txt} \
        MacOS/multidisplay{,-agent,ctl,-display} Frameworks/{libusb-1.0,libqrencode}.dylib; do
        [ -s "$app/Contents/$nome" ] || { echo "falta $nome" && return 1; }
    done
    for nome in 'Copyright 2026 Jerthon' 'Apache License' libdatachannel libjuice libsrtp usrsctp plog \
        'JSON for Modern C++' OpenSSL Opus libqrencode libusb 'Qt 6' \
        'GNU LESSER GENERAL PUBLIC LICENSE' 'GNU GENERAL PUBLIC LICENSE'; do
        grep -qF "$nome" "$avisos" || { echo "falta a licença de $nome" && return 1; }
    done
}

# Sem a proteção, qualquer programa poria código no agente e herdaria as permissões dele.
assinados() {
    local programa
    codesign --verify --deep --strict --verbose=2 "$app" || return
    for programa in "$programas"/*; do
        codesign --display --verbose "$programa" 2>&1 | grep 'flags=.*runtime' ||
            { echo "$programa está sem proteção" && return 1; }
    done
}

# Os programas e as bibliotecas, sem os textos e as imagens.
listar() {
    find "$app" -type f -exec file {} + | sed -n '/ (for architecture /!s/: *Mach-O.*//p' >"$obra/codigo.txt"
    cat "$obra/codigo.txt"
    grep -q '/MacOS/multidisplay$' "$obra/codigo.txt" && grep -q '/QtCore$' "$obra/codigo.txt"
}
cada() { tr '\n' '\0' <"$obra/codigo.txt" | xargs -0 "$@"; }

dois_processadores() {
    local arquivo
    while IFS= read -r arquivo; do
        lipo "$arquivo" -verify_arch arm64 x86_64 || { echo "$arquivo só tem $(lipo -archs "$arquivo")" && return 1; }
    done <"$obra/codigo.txt"
}

# O que estivesse em outra pasta, como a do Qt deste computador, faltaria no de quem instala.
sem_dependencias() {
    local programa
    cada otool -arch all -L | awk '/^\t/ { print $1 }' | sort -u >"$obra/usados.txt" || return
    for programa in "$programas"/*; do
        otool -arch all -l "$programa" | awk '$1 == "path" { print $2 }' >>"$obra/usados.txt" || return
    done
    cat "$obra/usados.txt"
    ! grep -Ev '^(/usr/lib|/System/Library|@rpath|@executable_path|@loader_path)/' "$obra/usados.txt"
}

macos_prometido() {
    local prometido exigido
    prometido=$(/usr/libexec/PlistBuddy -c 'Print :LSMinimumSystemVersion' "$app/Contents/Info.plist") || return
    exigido=$(cada otool -arch all -l | awk '$1 == "minos" { print $2 }' | sort -V | tail -n 1)
    echo "promete o macOS $prometido e exige o $exigido"
    [ -n "$exigido" ] && [ "$(printf '%s\n' "$prometido" "$exigido" | sort -V | tail -n 1)" = "$prometido" ]
}

estado() { "$programas/multidisplayctl" estado; }

# Um módulo ou leitor de imagens ausente aparece como aviso, com o endereço do arquivo QML.
abrir() {
    # O Qt usado para compilar não pode completar o que faltar no aplicativo.
    env -u QT_PLUGIN_PATH -u QML_IMPORT_PATH -u QML2_IMPORT_PATH QT_FORCE_STDERR_LOGGING=1 \
        "$programas/multidisplay" >"$obra/janela.log" 2>&1 &
    janela=$!
    for _ in {1..60}; do
        estado >"$obra/estado.json" && break
        sleep 0.5
    done
    sleep 3 # as telas ainda carregam as imagens
    cat "$obra/estado.json" "$obra/janela.log"
    grep -q '"system": "macos"' "$obra/estado.json" && kill -0 "$janela" && ! grep -q 'qrc:' "$obra/janela.log"
}

diagnosticar() {
    "$programas/multidisplayctl" diagnostico >"$obra/diagnostico.json" || return
    cat "$obra/diagnostico.json"
    ! grep -q 'nenhum codificador' "$obra/diagnostico.json"
}

fechar() {
    kill "$janela" && wait "$janela" 2>/dev/null
    "$programas/multidisplayctl" encerrar || return
    for _ in {1..20}; do
        pgrep -f "$programas/" || { janela='' && return; }
        sleep 0.5
    done
    echo "ainda há programas do aplicativo abertos" && return 1
}

conferir "o .dmg abre e entrega o aplicativo" copiar
[ -d "$app" ] || exit 1
conferir "tudo está nele, com as licenças de terceiros" completo
conferir "a assinatura cobre tudo e protege os programas" assinados
conferir "os programas e as bibliotecas são reconhecidos" listar
conferir "todos servem aos dois processadores" dois_processadores
conferir "nenhum depende do computador que compilou" sem_dependencias
conferir "todos rodam no macOS mais antigo prometido" macos_prometido
conferir "o agente responde" "$programas/multidisplay-agent" --versao
conferir "o programa da tela virtual responde" bash -c '"$0"; [ $? = 2 ]' "$programas/multidisplay-display"
if estado >/dev/null 2>&1; then
    echo "O MultiDisplay está em uso neste computador. Encerre-o e repita." >&2
    exit 1
fi
conferir "a janela abre e inicia o agente" abrir
conferir "há codificador para enviar a tela" diagnosticar
conferir "os dois se encerram" fechar
exit $((falhas > 0))
