#!/bin/bash
# Vida do pacote em um sistema limpo: instala, abre, atualiza e remove. Roda como administrador do
# container descartável de tools/package-test.sh, com /pacotes/atual e /pacotes/seguinte.
set -uo pipefail
programas=(multidisplay multidisplay-agent multidisplayctl)
ajustes=/root/.config/multidisplay/settings.json
# shellcheck source=tests/packaging/conferir.sh
. /ensaio/conferir.sh

# Sem os pacotes apenas recomendados: o que o próprio pacote exige tem de bastar.
if command -v dnf >/dev/null; then
    instalar() {
        dnf -y --setopt=install_weak_deps=False --setopt=keepcache=True \
            --setopt=system_cachedir=/baixados install "$@"
    }
    remover() { dnf -y remove multidisplay-host; }
    arquivos() { rpm -ql multidisplay-host; }
    versao() { rpm -q --queryformat '%{VERSION}-%{RELEASE}' multidisplay-host; }
    ferramentas=(systemd-udev desktop-file-utils)
    codec=(gstreamer1-plugin-openh264) # só recomendado, porque vem do repositório da Cisco
else
    export DEBIAN_FRONTEND=noninteractive
    mkdir -p /baixados/partial
    apt-get update -qq
    # Como administrador, para não deixar no cache arquivos de um usuário que só existe no container.
    instalar() {
        apt-get install -y --no-install-recommends -o Dir::Cache::Archives=/baixados \
            -o APT::Sandbox::User=root "$@"
    }
    remover() { apt-get purge -y multidisplay-host; }
    arquivos() { dpkg -L multidisplay-host; }
    versao() { dpkg-query -W -f '${Version}' multidisplay-host; }
    ferramentas=(systemd udev desktop-file-utils)
    codec=()
fi

bibliotecas() { ! ldd "${programas[@]/#//usr/bin/}" | grep 'not found'; }

licencas() {
    local texto nome
    texto=$(arquivos | grep -E '/multidisplay-host/(LICENSE|copyright)$')
    for nome in 'Copyright 2026 Jerthon' 'Apache License' libdatachannel libjuice libsrtp usrsctp plog \
        'JSON for Modern C++'; do
        grep -q "$nome" "$texto" || { echo "falta $nome em ${texto:-nenhum arquivo}" && return 1; }
    done
}

# Aberta sem tela, a janela precisa carregar todos os módulos QML e continuar no ar até ser encerrada.
# Um módulo ou leitor de imagens ausente aparece como aviso, com o endereço do arquivo QML. A saída vai
# para um arquivo: o agente que ela inicia continua no ar e seguraria um pipe aberto.
janela() {
    QT_QPA_PLATFORM=offscreen timeout 8 multidisplay >/tmp/janela.log 2>&1
    local fim=$?
    cat /tmp/janela.log
    [ "$fim" = 124 ] && ! grep -q 'qrc:' /tmp/janela.log
}

agente() {
    multidisplay-agent >/tmp/agente.log 2>&1 &
    local tentativa
    for tentativa in {1..50}; do
        multidisplayctl estado && return
        sleep 0.2
    done
    echo "sem resposta depois de $tentativa tentativas" && cat /tmp/agente.log
    return 1
}

codecs() {
    multidisplayctl diagnostico >/tmp/diagnostico.json || return
    cat /tmp/diagnostico.json
    ! grep -q 'Nenhum codec' /tmp/diagnostico.json
}

# As pastas do sistema, que o pacote também lista, continuam; as dele, não.
restos() {
    local caminho sobra=0
    while read -r caminho; do
        [ -e "$caminho" ] || continue
        [ -d "$caminho" ] && [[ $caminho != *multidisplay* ]] && continue
        echo "sobrou $caminho" && sobra=1
    done </tmp/arquivos.txt
    return $sobra
}

export XDG_RUNTIME_DIR=/tmp/sessao
mkdir -m 700 "$XDG_RUNTIME_DIR"

conferir "instala só com o que ele mesmo exige" instalar /pacotes/atual/multidisplay-host*
conferir "todas as bibliotecas existem" bibliotecas
conferir "as licenças de terceiros o acompanham" licencas
conferir "o agente responde" multidisplay-agent --versao
conferir "a linha de comando explica que falta o agente" bash -c '! multidisplayctl estado'
conferir "a janela abre" janela
conferir "ela deixou o agente no ar, e a linha de comando o encerra" multidisplayctl encerrar
((${#codec[@]} == 0)) || conferir "o codec recomendado existe" instalar "${codec[@]}"
conferir "o agente volta" agente
conferir "há codec para enviar a tela e receber a câmera" codecs

conferir "ferramentas de conferência" instalar "${ferramentas[@]}"
conferir "regra do cabo USB válida" udevadm verify /usr/lib/udev/rules.d/70-multidisplay.rules
conferir "serviço do systemd válido" systemd-analyze --user verify /usr/lib/systemd/user/multidisplay-agent.service
conferir "atalho do menu válido" desktop-file-validate /usr/share/applications/br.multidisplay.Host.desktop

mkdir -p "$(dirname "$ajustes")" && echo '{"displayName":"PC de ensaio"}' >"$ajustes"
antes=$(versao)
conferir "atualiza" instalar /pacotes/seguinte/multidisplay-host*
conferir "a versão mudou de $antes para $(versao)" [ "$antes" != "$(versao)" ]
conferir "o agente antigo, que ainda estava em uso, aceita ser encerrado" multidisplayctl encerrar
conferir "o agente atualizado responde" multidisplay-agent --versao
conferir "os ajustes da pessoa continuam" grep -q "PC de ensaio" "$ajustes"

arquivos >/tmp/arquivos.txt
conferir "remove" remover
conferir "nenhum arquivo do programa sobra" restos
conferir "os ajustes da pessoa não são apagados" grep -q "PC de ensaio" "$ajustes"
exit $((falhas > 0))
