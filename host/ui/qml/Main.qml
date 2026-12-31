// Janela do MultiDisplay Host.
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

ApplicationWindow {
    id: window

    // Último estado recebido e, dele, o aparelho em evidência. Nunca voltam a ser nulos, para as telas
    // não lerem campos ausentes; `Agent.ready` e `connected` é que decidem se elas aparecem.
    property var agent: null
    property var session: null
    property bool connected: false
    property string picked // a chave do aparelho em evidência
    property bool expecting: false // a pessoa pediu uma conexão: quem chegar entra em evidência
    readonly property var sessions: agent?.sessions ?? []
    // Também o que está em pausa: parar é a garantia de que nada disso volta sozinho.
    readonly property bool sharing: sessions.some(each => ["touch", "microphone", "camera"].some(
        name => each.features[name].state === "on" || each.features[name].wanted))
    // Os pedidos de todos os aparelhos, um por um.
    readonly property var requests: sessions.reduce((all, each) => all.concat(each.approvals.map(
        feature => ({ device: each.device.id, name: each.device.name, feature: feature }))), [])

    function refresh() {
        if (!Agent.ready)
            return
        const now = Agent.state.sessions
        const has = (list, key) => list.some(each => each.device.id === key)
        const arrived = expecting ? now.find(each => !has(sessions, each.device.id)) : undefined
        if (arrived)
            expecting = false
        const current = arrived ?? now.find(each => each.device.id === picked) ?? now[0]
        if (current)
            session = current
        picked = current?.device.id ?? ""
        connected = current !== undefined
        agent = Agent.state
    }
    function pick(key) {
        const found = sessions.find(each => each.device.id === key)
        if (!found)
            return
        expecting = false
        session = found
        picked = key
    }
    Component.onCompleted: refresh()
    Connections {
        target: Agent
        function onStateChanged() { window.refresh() }
    }

    // Escala e orientação redimensionam as janelas abertas e esperam a confirmação da pessoa. Mover a
    // tela não mexe nelas: vale assim que a pessoa a solta, e dá para desfazer.
    property real newScale: 0
    property string newOrientation: ""
    readonly property var preferences: session?.preferences ?? ({})
    readonly property real scale: preferences.scale || 1
    readonly property bool pending: (newScale && newScale !== scale)
        || (newOrientation && newOrientation !== preferences.orientation)
    property var previous: null // { key, spot }: onde a tela de um aparelho estava antes de mudar

    function forgetChanges() {
        newScale = 0
        newOrientation = ""
    }
    function applyChanges(spot) {
        if (newOrientation && newOrientation !== preferences.orientation)
            Agent.call("set_orientation", { device: picked, orientation: newOrientation })
        if (newScale && newScale !== scale)
            arrange(picked, spot, newScale)
        forgetChanges()
    }
    function arrange(key, spot, scale) {
        Agent.call("arrange", Object.assign({ device: key, side: "right", scale: scale }, spot))
    }

    visible: true
    width: 1000
    height: 700
    minimumWidth: 780
    minimumHeight: 560
    title: "MultiDisplay"
    color: Theme.window
    font.pixelSize: Theme.body
    onPickedChanged: forgetChanges()
    onConnectedChanged: previous = null

    header: Rectangle {
        color: Theme.window
        implicitHeight: 72
        RowLayout {
            anchors { fill: parent; leftMargin: Theme.margin; rightMargin: Theme.margin }
            Image {
                source: "qrc:/marca/logo-fundo-" + (Theme.dark ? "escuro" : "claro") + ".svg"
                sourceSize.height: 34
                Accessible.role: Accessible.Graphic
                Accessible.name: "MultiDisplay"
            }
            Item { Layout.fillWidth: true }
            TabBar {
                id: tabs
                objectName: "abas"
                background: null
                spacing: 4
                Repeater {
                    model: [qsTr("Conexões"), qsTr("Aparelhos"), qsTr("Ajustes")]
                    delegate: TabButton {
                        id: tab
                        required property string modelData
                        text: modelData
                        width: implicitWidth
                        implicitHeight: 40
                        leftPadding: 16
                        rightPadding: 16
                        font.pixelSize: Theme.body
                        font.weight: checked ? Font.DemiBold : Font.Normal
                        contentItem: Text {
                            text: tab.text
                            font: tab.font
                            color: tab.checked ? Theme.accent : Theme.text
                            horizontalAlignment: Text.AlignHCenter
                            verticalAlignment: Text.AlignVCenter
                        }
                        background: Item {
                            Rectangle {
                                anchors { bottom: parent.bottom; horizontalCenter: parent.horizontalCenter }
                                width: parent.width - 32
                                height: 3
                                radius: 1.5
                                color: Theme.accent
                                visible: tab.checked
                            }
                            Rectangle {
                                anchors.fill: parent
                                radius: 12
                                color: "transparent"
                                border.width: 2
                                border.color: Theme.accent
                                visible: tab.visualFocus
                            }
                        }
                    }
                }
            }
        }
    }

    // Enquanto o agente não responde.
    ColumnLayout {
        anchors.centerIn: parent
        width: 420
        visible: !Agent.ready
        spacing: 14
        Text {
            Layout.fillWidth: true
            text: Agent.outdated ? qsTr("O MultiDisplay foi atualizado")
                : Agent.missing ? qsTr("O MultiDisplay não iniciou") : qsTr("Iniciando…")
            color: Theme.text
            font.family: Theme.heading
            font.pixelSize: Theme.title
            font.weight: Font.Bold
            horizontalAlignment: Text.AlignHCenter
        }
        Text {
            Layout.fillWidth: true
            text: Agent.outdated
                ? qsTr("O aparelho conectado ainda usa a versão anterior. Reiniciar encerra a conexão dele, e depois é só conectar de novo.")
                : Agent.missing
                ? qsTr("Se o sistema pediu a senha do cofre, responda ao pedido. Depois tente de novo.")
                : qsTr("Se o sistema pedir a senha do cofre, é para proteger a chave deste computador.")
            color: Theme.muted
            font.pixelSize: Theme.body
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
        }
        PillButton {
            objectName: "reiniciar"
            Layout.alignment: Qt.AlignHCenter
            visible: Agent.outdated || Agent.missing
            text: Agent.outdated ? qsTr("Reiniciar agora") : qsTr("Tentar de novo")
            onClicked: Agent.outdated ? Agent.call("quit") : Agent.restart()
        }
    }

    Loader {
        anchors.fill: parent
        active: window.agent !== null
        visible: Agent.ready
        sourceComponent: StackLayout {
            currentIndex: tabs.currentIndex

            RowLayout {
                spacing: 0
                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    Layout.margins: Theme.margin
                    Layout.topMargin: 8
                    spacing: 18

                    Text {
                        Layout.fillWidth: true
                        visible: window.agent.ephemeral
                        text: qsTr("O cofre de senhas do sistema não está disponível. Os pareamentos valem só até o MultiDisplay fechar.")
                        color: Theme.danger
                        font.pixelSize: Theme.body
                        wrapMode: Text.Wrap
                    }
                    Desk {
                        id: desk
                        objectName: "mesa"
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        tablets: window.sessions.map(each => ({
                            key: each.device.id,
                            name: each.device.name,
                            alias: each.names.screen,
                            output: each.screenOutput,
                            display: each.screen.width > 0 ? each.screen : { width: 1280, height: 800 },
                            // No Windows as telas são medidas em pixels, qualquer que seja a escala.
                            zoom: window.agent.system === "windows" ? 1 : each.preferences.scale || 1,
                            place: each.preferences,
                            // Repetindo a do computador, ela não aparece no sistema como mais uma.
                            open: each.screenPhase === "open" && !each.mirrored,
                            movable: window.agent.placement && each.features.screen.state === "on" && !each.mirrored,
                            caption: Texts.size(each.screen)
                        }))
                        picked: window.picked
                        onChosen: key => window.pick(key)
                        onMoved: (key, spot, before) => {
                            window.previous = before.side ? { key: key, spot: before } : null
                            window.arrange(key, spot, window.sessions.find(
                                each => each.device.id === key)?.preferences.scale || 1)
                        }
                    }
                    DeskNotice {
                        Layout.fillWidth: true
                        visible: window.connected
                        desk: desk
                        pending: window.pending
                        asking: window.session?.screenPhase === "asking"
                        misplaced: window.session?.misplaced ?? false
                        mirrored: window.session?.mirrored ?? false
                        undoable: window.previous?.key === window.picked
                        onCanceled: window.forgetChanges()
                        onApplied: window.applyChanges(desk.spot)
                        onUndone: desk.put(window.previous.spot)
                    }

                    Flow {
                        Layout.fillWidth: true
                        visible: window.connected
                        spacing: 22
                        Choice {
                            label: qsTr("Tamanho do texto")
                            visible: window.agent.placement
                            options: [
                                { value: 1, text: "100%" }, { value: 1.25, text: "125%" },
                                { value: 1.5, text: "150%" }, { value: 2, text: "200%" }
                            ]
                            value: window.newScale || window.scale
                            onChosen: value => window.newScale = value
                        }
                        Choice {
                            label: qsTr("Orientação")
                            options: [
                                { value: "automatic", text: qsTr("Automática") },
                                { value: "landscape", text: qsTr("Paisagem") },
                                { value: "portrait", text: qsTr("Retrato") }
                            ]
                            value: window.newOrientation || window.preferences.orientation
                            onChosen: value => window.newOrientation = value
                        }
                        Choice {
                            label: qsTr("Quando faltar desempenho")
                            options: [
                                { value: "automatic", text: qsTr("Equilibrar") },
                                { value: "reading", text: qsTr("Manter nitidez") },
                                { value: "fluidity", text: qsTr("Manter fluidez") }
                            ]
                            value: window.preferences.profile
                            onChosen: value => Agent.call("set_profile", { device: window.picked, profile: value })
                        }
                        PillButton {
                            visible: !window.agent.placement
                            text: qsTr("Posicionar nos ajustes do sistema")
                            onClicked: Agent.call("open_display_settings")
                        }
                    }
                }

                Rectangle {
                    Layout.fillHeight: true
                    Layout.preferredWidth: 1
                    Layout.bottomMargin: Theme.margin
                    color: Theme.line
                }
                ColumnLayout {
                    Layout.preferredWidth: 360
                    Layout.fillWidth: false
                    Layout.fillHeight: true
                    spacing: 0
                    ScrollView {
                        id: side
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        contentWidth: availableWidth
                        contentHeight: column.implicitHeight + 16
                        ColumnLayout {
                            id: column
                            x: 24
                            y: 8
                            width: side.availableWidth - 48
                            spacing: 18
                            Repeater {
                                model: window.requests.length
                                delegate: ApprovalCard {
                                    required property int index
                                    Layout.fillWidth: true
                                    request: window.requests[index] ?? ({ device: "", name: "", feature: "" })
                                }
                            }
                            ConnectPanel {
                                Layout.fillWidth: true
                                agent: window.agent
                                picked: window.picked
                                onChosen: key => window.pick(key)
                                onConnecting: window.expecting = true
                            }
                            Rectangle {
                                Layout.fillWidth: true
                                Layout.preferredHeight: 1
                                visible: window.connected
                                color: Theme.line
                            }
                            Item {
                                Layout.fillWidth: true
                                implicitHeight: panel.implicitHeight
                                visible: window.connected
                                Loader {
                                    id: panel
                                    width: parent.width
                                    active: window.connected
                                    sourceComponent: SessionPanel {
                                        session: window.session
                                        system: window.agent.system
                                        named: window.sessions.length > 1
                                    }
                                }
                                // Se o aparelho em evidência cair, o painel passa ao seguinte sob o mouse.
                                ClickGuard { subject: window.picked }
                            }
                        }
                    }
                    // Fora da rolagem: parar tudo, em todos os aparelhos, precisa estar sempre à vista.
                    PillButton {
                        objectName: "parar"
                        Layout.fillWidth: true
                        Layout.leftMargin: 24
                        Layout.rightMargin: 24
                        Layout.topMargin: 14
                        Layout.bottomMargin: Theme.margin
                        visible: window.connected
                        text: qsTr("Parar compartilhamento")
                        danger: true
                        enabled: window.sharing
                        onClicked: Agent.call("stop_sharing")
                    }
                }
            }
            DevicesPage { agent: window.agent }
            SettingsPage { agent: window.agent }
        }
    }

    Loader {
        anchors.fill: parent
        active: window.agent !== null
        sourceComponent: Item {
            PairingPopup {
                pairing: window.agent.pairing
                address: window.agent.address
                onAnswered: window.expecting = true
            }
        }
    }

    // Aviso passageiro de um pedido recusado pelo agente.
    Rectangle {
        id: toast
        anchors { bottom: parent.bottom; horizontalCenter: parent.horizontalCenter; bottomMargin: 24 }
        width: Math.min(message.implicitWidth + 40, parent.width - 48)
        height: message.implicitHeight + 22
        radius: height / 2
        color: Theme.dark ? "#FFFFFF" : Theme.navy
        visible: hide.running
        Text {
            id: message
            anchors.centerIn: parent
            color: Theme.dark ? Theme.navy : "#FFFFFF"
            font.pixelSize: Theme.body
            Accessible.role: Accessible.AlertMessage
            Accessible.name: text
        }
        Timer { id: hide; interval: 6000 }
        Connections {
            target: Agent
            function onFailed(text) {
                message.text = qsTr("Não deu certo: %1.").arg(text)
                hide.restart()
            }
        }
    }
}
