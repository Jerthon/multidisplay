#!/bin/bash
# Vida do instalador do Windows em um sistema limpo, que aqui é o Wine: instala, abre, atualiza e remove.
# Roda no container de tools/package-test.sh, com /pacotes/atual e /pacotes/seguinte. O driver, a câmera e
# o firewall só existem no Windows de verdade, onde lifecycle.ps1 os confere.
set -uo pipefail
# shellcheck source=tests/packaging/conferir.sh
. /ensaio/conferir.sh
export WINEPREFIX=/tmp/windows WINEDEBUG=-all WINEDLLOVERRIDES='mscoree,mshtml=' DISPLAY=:9
export XDG_RUNTIME_DIR=/tmp/sessao LIBGL_ALWAYS_SOFTWARE=1
mkdir -m 700 "$XDG_RUNTIME_DIR" && mkdir "$WINEPREFIX"
pasta="$WINEPREFIX/drive_c/Program Files/MultiDisplay"
registro='HKLM\Software\Microsoft\Windows\CurrentVersion\Uninstall\MultiDisplay'
camera='HKLM\Software\Classes\CLSID\{823BF15D-55D0-4C0D-8CDC-36A2B8552220}'

rodar() { timeout -k 5 40 wine "$@" | tr -d '\r'; }
programa() { rodar "$pasta/$1.exe" "${@:2}"; }
valor() { rodar reg query "$1" /v "$2" | sed -nE "s/^ +$2 +REG_[A-Z]+ +//p"; }
instalar() { timeout -k 5 100 wine "$1"/MultiDisplay-*.exe /S; }

# O Qt só escreve em um arquivo se for pedido, e o Wine não repassa as opções dele: vão pelo registro.
opcao() { wine reg add 'HKCU\Environment' /v "$1" /d "$2" /f; }
preparar() {
    Xvfb :9 -screen 0 1280x800x24 -nolisten tcp >/dev/null 2>&1 &
    sleep 1
    wineserver -p && wine cmd /c ver && opcao QT_FORCE_STDERR_LOGGING 1 && opcao QT_QUICK_BACKEND software
}

completo() {
    local nome
    for nome in multidisplay.exe multidisplay-agent.exe multidisplayctl.exe multidisplay-service.exe \
        multidisplay-camera.dll desinstalar.exe driver/MttVDD.{inf,cat,dll} licencas/{multidisplay,bibliotecas}.txt; do
        [ -s "$pasta/$nome" ] || { echo "falta $nome" && return 1; }
    done
    for nome in 'Copyright 2026 Jerthon' 'Apache License' libdatachannel OpenSSL Opus libqrencode \
        'Virtual Display Driver'; do
        grep -q "$nome" "$pasta/licencas/multidisplay.txt" || { echo "falta a licença de $nome" && return 1; }
    done
}

# Só com o que foi instalado: as bibliotecas do ambiente de compilação não estão no caminho do Wine.
janela() {
    timeout -k 5 12 wine "$pasta/multidisplay.exe" >/tmp/janela.log 2>&1
    local fim=$?
    cat /tmp/janela.log
    [ "$fim" = 124 ] && ! grep -qE 'qrc:|module' /tmp/janela.log
}

aparece() { [ "$(valor "$1" "$2")" = "$3" ] || { echo "em $1, $2 é $(valor "$1" "$2")" && return 1; }; }
servico() { rodar sc query MultiDisplayTela | grep -q 'STATE'; }

# O desinstalador continua em uma cópia, depois de devolver o controle.
sumiu() {
    for _ in {1..60}; do
        [ -e "$pasta" ] || return 0
        sleep 0.5
    done
    ls -R "$pasta" && return 1
}

conferir "o Windows de ensaio começa" preparar
conferir "instala sem perguntas" instalar /pacotes/atual
conferir "tudo está na pasta, com as licenças de terceiros" completo
conferir "o Windows conhece o programa" aparece "$registro" DisplayName MultiDisplay
conferir "há um atalho no menu Iniciar" test -s "$WINEPREFIX/drive_c/ProgramData/Microsoft/Windows/Start Menu/Programs/MultiDisplay.lnk"
conferir "o serviço da tela existe" servico
conferir "a câmera está registrada" aparece "$camera\\InprocServer32" ThreadingModel Both
conferir "o agente responde" programa multidisplay-agent --versao
conferir "a linha de comando explica que falta o agente" bash -c "! wine '$pasta/multidisplayctl.exe' estado"
conferir "a janela abre" janela
conferir "ela deixou o agente no ar" programa multidisplayctl estado

ajustes=$(echo "$WINEPREFIX"/drive_c/users/*/AppData/Local/MultiDisplay/settings.json)
mkdir -p "$(dirname "$ajustes")" && echo '{"displayName":"PC de ensaio"}' >"$ajustes"
antes=$(valor "$registro" DisplayVersion)
conferir "atualiza com o programa aberto" instalar /pacotes/seguinte
conferir "a versão mudou de $antes para $(valor "$registro" DisplayVersion)" [ "$antes" != "$(valor "$registro" DisplayVersion)" ]
conferir "tudo continua na pasta" completo
conferir "o serviço da tela continua" servico
conferir "o agente antigo saiu" bash -c "! wine '$pasta/multidisplayctl.exe' estado"
conferir "os ajustes da pessoa continuam" grep -q "PC de ensaio" "$ajustes"

conferir "remove" programa desinstalar /S
conferir "a pasta some" sumiu
conferir "o serviço some" bash -c '! wine sc query MultiDisplayTela | grep -q STATE'
conferir "o registro da câmera some" bash -c "! wine reg query '$camera'"
conferir "o Windows esquece o programa" bash -c "! wine reg query '$registro'"
conferir "o atalho some" test ! -e "$WINEPREFIX/drive_c/ProgramData/Microsoft/Windows/Start Menu/Programs/MultiDisplay.lnk"
conferir "os ajustes da pessoa não são apagados" grep -q "PC de ensaio" "$ajustes"
wineserver -k
exit $((falhas > 0))
