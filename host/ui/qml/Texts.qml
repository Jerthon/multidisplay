// Frases da interface para cada situação informada pelo agente.
pragma Singleton
import QtQuick

QtObject {
    readonly property var names: ({
        screen: qsTr("Tela"),
        touch: qsTr("Toque"),
        playback: qsTr("Som do PC"),
        microphone: qsTr("Microfone"),
        camera: qsTr("Câmera")
    })
    // Onde a tela de um aparelho está: "abaixo do computador, centralizada". `neighbor` diz em que ela
    // encosta, já com a preposição.
    function spot(value, neighbor) {
        const side = {
            right: qsTr("à direita"), left: qsTr("à esquerda"), above: qsTr("acima"), below: qsTr("abaixo")
        }[value.side]
        if (!side)
            return qsTr("longe das outras telas")
        const where = side + " " + neighbor
        if (value.shift !== 0)
            return where
        const sideways = value.side === "right" || value.side === "left"
        const align = {
            start: sideways ? qsTr("alinhada em cima") : qsTr("alinhada à esquerda"),
            center: qsTr("centralizada"),
            end: sideways ? qsTr("alinhada embaixo") : qsTr("alinhada à direita")
        }[value.align]
        return where + ", " + align
    }

    // Por que uma função está desligada ou uma sessão terminou, com o que fazer.
    function reason(code) {
        switch (code) {
        case "permission_denied": return qsTr("A permissão foi negada. Ative de novo para pedir outra vez.")
        case "sensor_busy": return qsTr("Outro aplicativo do aparelho está usando este recurso.")
        case "unsupported": return qsTr("Não há suporte neste computador ou aparelho.")
        case "link_lost": return qsTr("A conexão caiu. Confira o cabo ou a rede e conecte de novo.")
        case "background": return qsTr("O MultiDisplay saiu da frente no aparelho.")
        case "locked": return qsTr("O computador foi bloqueado.")
        case "revoked": return qsTr("O acesso foi revogado.")
        case "timeout": return qsTr("O aparelho não respondeu a tempo.")
        case "protocol_error": return qsTr("As versões do MultiDisplay são incompatíveis. Atualize os dois lados.")
        case "not_paired": return qsTr("O aparelho ainda não está pareado. Conecte de novo e confirme nos dois.")
        case "busy": return qsTr("Já há quatro aparelhos conectados. Desconecte um deles para usar este.")
        case "congestion": return qsTr("Rede congestionada. O cabo USB é mais estável.")
        case "thermal": return qsTr("O aparelho está quente demais.")
        case "performance": return qsTr("O aparelho ou o computador está sobrecarregado.")
        case "internal": return qsTr("Algo falhou. Tente de novo; se continuar, veja o diagnóstico em Ajustes.")
        }
        return ""
    }

    // Por que a conexão terminou. Aqui, sem suporte só pode ser a versão do protocolo, e permissão
    // negada, o pareamento.
    function ending(code) {
        if (code === "permission_denied")
            return qsTr("O pareamento foi recusado no aparelho. Conecte de novo para tentar outra vez.")
        if (code === "background")
            return qsTr("O MultiDisplay saiu da frente no aparelho. Abra-o de novo para continuar.")
        if (code === "locked")
            return qsTr("O computador dormiu ou trocou de usuário. Com o MultiDisplay aberto no aparelho, a conexão volta sozinha.")
        return reason(code === "unsupported" ? "protocol_error" : code)
    }

    // Uma função marcada que está parada e volta sozinha: quando. Vazio para uma falha, que espera a
    // pessoa.
    function pause(code, name) {
        switch (code) {
        case "none": return name === "touch" ? qsTr("Em pausa. Liga junto com a tela.")
                : qsTr("Em pausa. Volta com a conexão.")
        case "link_lost": return qsTr("Em pausa. Volta com a conexão.")
        case "background": return qsTr("Em pausa. Volta quando o MultiDisplay estiver aberto no aparelho.")
        case "thermal": return qsTr("Em pausa. Volta quando o aparelho esfriar.")
        case "locked": return qsTr("Em pausa. Volta quando o computador for desbloqueado.")
        }
        return ""
    }

    function featureState(status, name) {
        switch (status.state) {
        case "on": return qsTr("Ligado")
        case "requested": return name === "touch" || name === "screen"
                ? qsTr("Aguardando autorização neste computador") : qsTr("Aguardando resposta no aparelho")
        case "unavailable": return qsTr("Indisponível. %1").arg(reason(status.reason) || reason("unsupported"))
        }
        const later = status.wanted ? pause(status.reason, name) : ""
        if (later)
            return later
        // No GNOME, o toque é uma chave à parte na janela de autorização, e começa desligada.
        if (name === "touch" && status.reason === "permission_denied")
            return qsTr("Desligado. O sistema não liberou o toque. Ligue de novo e permita a interação remota na janela do sistema.")
        const why = ["none", "user_request"].includes(status.reason) ? "" : reason(status.reason)
        if (!why)
            return qsTr("Desligado")
        return (status.wanted ? qsTr("Parado. %1") : qsTr("Desligado. %1")).arg(why)
    }

    // O que um aparelho capta ou controla agora: "toque, câmera".
    function inUse(session) {
        return ["touch", "microphone", "camera"].filter(name => session?.features[name].state === "on")
            .map(name => names[name].toLowerCase()).join(", ")
    }

    // Em que pé está um aparelho da lista e o que falta para conectar. Vazio quando só resta explicar o
    // que deu errado.
    function situation(device, session) {
        switch (device.status) {
        case "available":
            return !device.port ? qsTr("Por perto, com o MultiDisplay aberto.")
                : device.paired ? qsTr("No cabo, pronto para conectar.") : qsTr("No cabo. Ainda não foi pareado.")
        case "switching": return qsTr("Preparando o aparelho…")
        case "waiting_app": return qsTr("Abra o MultiDisplay no aparelho e aceite o acesso USB.")
        case "opening": return qsTr("Conectando…")
        case "connected": {
            const used = inUse(session)
            const where = session?.route === "usb" ? qsTr("Conectado pelo cabo.") : qsTr("Conectado pela rede local.")
            return used ? where + " " + qsTr("Em uso: %1.").arg(used) : where
        }
        case "suspended": return qsTr("O aparelho parou de responder.")
        case "waiting": return qsTr("Conexão perdida. A tela fica reservada por 5 segundos.")
        case "no_access": return qsTr("O sistema negou o acesso ao cabo. Veja o diagnóstico em Ajustes.")
        case "unsupported": return qsTr("Este aparelho não aceita conexão direta. Use o Wi-Fi.")
        }
        return ""
    }

    // Uma rede deste computador, entre as que a pessoa pode escolher.
    function network(item) {
        return (item.phone ? qsTr("Cabo USB do aparelho") : item.wireless ? qsTr("Wi-Fi") : qsTr("Cabo de rede"))
            + " " + item.address
    }

    function size(value) {
        return value && value.width ? value.width + " × " + value.height : ""
    }
}
