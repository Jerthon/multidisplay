// Ajustes deste computador e diagnóstico.
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

ScrollView {
    id: root

    required property var agent
    readonly property var settings: agent.settings
    // No Linux, é o sistema que autoriza a tela e o toque de um aparelho, e ele pergunta à pessoa.
    readonly property bool asks: agent.system === "linux"
    property var checks: null // resultado do diagnóstico; nulo até a pessoa pedir
    property bool checking: false

    function change(values) {
        Agent.call("set_settings", values)
    }

    // Um diagnóstico sem resposta, porque o agente caiu ou recusou, não pode prender o botão.
    Connections {
        target: Agent
        function onStateChanged() {
            if (!Agent.ready)
                root.checking = false
        }
        function onFailed() { root.checking = false }
    }

    // Título de um grupo de ajustes.
    component Heading: Text {
        Layout.topMargin: 18
        color: Theme.text
        font.family: Theme.heading
        font.pixelSize: 16
        font.weight: Font.Bold
    }
    // Ajuste de ligar e desligar. A situação também vai em texto, para não depender da cor.
    component Toggle: RowLayout {
        id: toggle
        property string key
        property string title
        property string detail
        Layout.fillWidth: true
        spacing: 12
        ColumnLayout {
            Layout.fillWidth: true
            spacing: 1
            Text { text: toggle.title; color: Theme.text; font.pixelSize: Theme.body }
            Text {
                Layout.fillWidth: true
                text: (root.settings[toggle.key] ? qsTr("Ligado. ") : qsTr("Desligado. ")) + toggle.detail
                color: Theme.muted
                font.pixelSize: Theme.small
                wrapMode: Text.Wrap
            }
        }
        SwitchPill {
            on: root.settings[toggle.key]
            Accessible.name: toggle.title
            onRequested: value => root.change({ [toggle.key]: value })
        }
    }

    contentWidth: availableWidth

    ColumnLayout {
        x: Theme.margin
        width: Math.min(root.availableWidth - 2 * Theme.margin, 640)
        spacing: 12

        Heading { Layout.topMargin: Theme.margin; text: qsTr("Nome deste computador") }
        RowLayout {
            Layout.fillWidth: true
            spacing: 10
            TextField {
                id: name
                objectName: "nome"
                // Ligado direto ao texto, o estado que chega a cada segundo apagaria o que a pessoa digita.
                readonly property string saved: root.settings.displayName
                onSavedChanged: text = saved
                Component.onCompleted: text = saved
                Layout.fillWidth: true
                implicitHeight: 40
                leftPadding: 16
                maximumLength: 40
                color: Theme.text
                font.pixelSize: Theme.body
                Accessible.name: qsTr("Nome deste computador")
                background: Rectangle {
                    radius: 12
                    color: Theme.window
                    border.width: name.activeFocus ? 2 : 1
                    border.color: name.activeFocus ? Theme.accent : Theme.line
                }
                onAccepted: save.click()
            }
            PillButton {
                id: save
                objectName: "salvar-nome"
                text: qsTr("Salvar nome")
                enabled: name.text.trim() !== "" && name.text !== root.settings.displayName
                onClicked: root.change({ displayName: name.text.trim() })
            }
        }
        Text {
            Layout.fillWidth: true
            text: qsTr("Aparece no aparelho e na rede enquanto a descoberta estiver aberta. Evite usar o seu nome.")
            color: Theme.muted
            font.pixelSize: Theme.small
            wrapMode: Text.Wrap
        }

        // Desligada de fábrica: o agente não escuta em rede nenhuma até a pessoa escolher uma.
        Heading { text: qsTr("Rede local") }
        Choice {
            Layout.fillWidth: true
            options: [{ value: "", text: qsTr("Desligada") }].concat(root.agent.interfaces.map(item => ({
                value: item.name,
                text: Texts.network(item)
            })))
            value: root.settings.networkInterface
            onChosen: value => root.change({ networkInterface: value })
            label: qsTr("O MultiDisplay só aceita conexões pela rede escolhida.")
        }

        Heading { text: qsTr("Ao conectar") }
        Text {
            Layout.fillWidth: true
            text: qsTr("O MultiDisplay lembra o que você deixou ligado em cada aparelho: tela, toque, som, microfone e câmera.")
            color: Theme.muted
            font.pixelSize: Theme.small
            wrapMode: Text.Wrap
        }
        Toggle {
            key: "startScreen"
            title: qsTr("Abrir a tela do aparelho")
            detail: qsTr("Vale para cada um até você ligar ou desligar a tela dele.")
                + (root.asks ? " " + qsTr("O sistema ainda pode pedir a sua autorização.") : "")
        }
        Toggle {
            visible: root.asks
            key: "rememberScreen"
            title: qsTr("Lembrar a autorização da tela")
            detail: qsTr("Quando ligado, a janela do sistema oferece não perguntar de novo. Desligar esquece o que foi lembrado.")
        }
        Toggle {
            visible: root.asks
            key: "touchWithScreen"
            title: qsTr("Preparar o toque junto com a tela")
            detail: qsTr("Evita reabrir a tela para ligar o toque depois. Ele só liga quando você marcar.")
        }
        Toggle {
            visible: root.agent.system !== "windows"
            key: "usbAutomatic"
            title: qsTr("Conectar assim que o cabo for ligado")
            detail: qsTr("Só para aparelhos já pareados.")
        }

        Heading { text: qsTr("Resolução máxima") }
        Choice {
            Layout.fillWidth: true
            label: qsTr("Lado menor da imagem. Resoluções maiores pedem mais do computador e da conexão.")
            options: [
                { value: 800, text: qsTr("800, econômica") },
                { value: 1200, text: qsTr("1200, Full HD") },
                { value: 1600, text: qsTr("1600, alta") }
            ]
            value: root.settings.maxShortSide
            onChosen: value => root.change({ maxShortSide: value })
        }

        Heading { text: qsTr("Diagnóstico") }
        Flow {
            Layout.fillWidth: true
            spacing: 8
            PillButton {
                objectName: "diagnostico"
                text: root.checking ? qsTr("Verificando…") : qsTr("Verificar computador")
                enabled: !root.checking
                onClicked: {
                    root.checking = true
                    Agent.call("diagnose", {}, result => { root.checks = result; root.checking = false })
                }
            }
            PillButton {
                objectName: "relatorio"
                text: qsTr("Copiar relatório técnico")
                onClicked: {
                    report.show([])
                    const parts = []
                    for (const session of root.agent.sessions)
                        Agent.call("metrics", { device: session.device.id }, result => report.show(parts, result))
                }
            }
            // No QML, só um campo de texto alcança a área de transferência.
            TextEdit {
                id: report
                objectName: "texto-do-relatorio"
                visible: false
                // Cada aparelho responde à sua vez, e o texto copiado cresce a cada resposta.
                function show(parts, part) {
                    if (part)
                        parts.push(JSON.stringify(part, null, 2))
                    text = parts.join("\n\n") || qsTr("Nenhum aparelho conectado.")
                    selectAll()
                    copy()
                }
            }
        }
        Repeater {
            model: root.checks
            delegate: ColumnLayout {
                id: check
                required property var modelData
                Layout.fillWidth: true
                spacing: 1
                Text {
                    text: check.modelData.title + ": " + ({ ok: qsTr("pronto"), warning: qsTr("pode melhorar"), missing: qsTr("falta resolver") })[check.modelData.result]
                    color: check.modelData.result === "missing" ? Theme.danger : Theme.text
                    font.pixelSize: Theme.body
                    font.weight: Font.DemiBold
                }
                // Selecionável: a solução pode ser um comando para colar em um terminal.
                TextEdit {
                    Layout.fillWidth: true
                    text: check.modelData.detail + (check.modelData.fix ? " " + check.modelData.fix : "")
                    textFormat: TextEdit.PlainText
                    readOnly: true
                    selectByMouse: true
                    color: Theme.muted
                    selectionColor: Theme.accent
                    selectedTextColor: Theme.accentInk
                    font.pixelSize: Theme.small
                    wrapMode: TextEdit.Wrap
                }
            }
        }
        Text {
            Layout.topMargin: 18
            Layout.bottomMargin: Theme.margin
            text: qsTr("MultiDisplay %1").arg(root.agent.version)
            color: Theme.muted
            font.pixelSize: Theme.small
        }
    }
}
