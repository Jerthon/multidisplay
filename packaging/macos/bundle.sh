#!/bin/bash
# Termina o MultiDisplay.app que o CPack reuniu, com o ícone, o Qt e a assinatura, e o guarda em um .dmg.
# Uso: bundle.sh <pasta do MultiDisplay.app> <macdeployqt> <arquivo .dmg>
set -euo pipefail
raiz=$(cd "$(dirname "$0")/../.." && pwd)
pasta=$1 macdeployqt=$2 imagem=$3
app=$pasta/MultiDisplay.app
conteudo=$app/Contents

obra=$(mktemp -d)
trap 'rm -rf "$obra"' EXIT
icones=$obra/MultiDisplay.iconset
mkdir "$icones"
for lado in 16 32 128 256 512; do
    cp "$raiz/assets/icones/$lado.png" "$icones/icon_${lado}x$lado.png"
    # As telas Retina usam o dobro. O maior que existe é o de 512, e o macOS amplia a partir dele.
    dobro=$raiz/assets/icones/$((lado * 2)).png
    if [ -f "$dobro" ]; then cp "$dobro" "$icones/icon_${lado}x$lado@2x.png"; fi
done
iconutil --convert icns --output "$conteudo/Resources/MultiDisplay.icns" "$icones"

# Traz o Qt, os complementos dele e os módulos que as telas importam.
"$macdeployqt" "$app" "-qmldir=$raiz/host/ui/qml" -no-codesign
# Os leitores de banco de dados vêm juntos sem ninguém pedir, e alguns procuram programas que só existem no
# computador de quem compilou o Qt.
rm -r "$conteudo/PlugIns/sqldrivers"

# Um Mac com processador da Apple não abre nada sem assinatura. Esta, sem certificado, só comprova que nada
# mudou desde aqui. É de dentro para fora: cada uma cobre as anteriores.
assinar() { codesign --force --sign - "$@"; }
find "$conteudo/Frameworks" "$conteudo/PlugIns" -type f -name '*.dylib' -print0 |
    while IFS= read -r -d '' arquivo; do assinar "$arquivo"; done
for estrutura in "$conteudo"/Frameworks/*.framework; do assinar "$estrutura"; done
# Com a proteção "runtime", outro programa não consegue pôr código nestes, que têm licença para gravar a
# tela e mover o mouse. Sem certificado, o macOS não vê que as bibliotecas são da casa, e é preciso dizer
# que elas podem entrar.
proteger() { assinar --options runtime "$@"; }
direitos=$raiz/packaging/macos/programas.entitlements
proteger --identifier br.multidisplay.Host.display "$conteudo/MacOS/multidisplay-display"
proteger --identifier br.multidisplay.Host.ctl "$conteudo/MacOS/multidisplayctl"
proteger --identifier br.multidisplay.Host.agent --entitlements "$direitos" \
    "$conteudo/MacOS/multidisplay-agent"
proteger --entitlements "$direitos" "$app"
codesign --verify --deep --strict "$app"

ln -s /Applications "$pasta/Aplicativos"
# Logo depois de escrever tanto, o próprio macOS às vezes ainda segura um dos arquivos, e o hdiutil desiste.
for tentativa in 1 2 3 4 5; do
    hdiutil create -ov -volname MultiDisplay -format ULFO -srcfolder "$pasta" "$imagem" && break
    [ "$tentativa" = 5 ] && exit 1
    sleep 5
done
