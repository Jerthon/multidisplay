// Um aparelho encontrado: quem é, em que pé está e o botão que o conecta ou não.
import QtQuick
import QtQuick.Layouts

Item {
    id: root

    required property var device // a linha dele no estado do agente
    property var session: null   // a conexão dele, quando há uma
    property bool pickable: false // há mais de um conectado, e este pode ser posto em evidência
    property bool picked: false
    signal chosen()
    signal connecting()

    readonly property bool connected: ["connected", "suspended", "waiting"].includes(device.status)
    readonly property bool underway: ["switching", "waiting_app", "opening"].includes(device.status)
    readonly property bool stuck: ["no_access", "unsupported"].includes(device.status)
    readonly property string command: connected ? "disconnect" : underway ? "cancel" : "connect"
    readonly property string name: device.name || qsTr("Aparelho no cabo")
    readonly property string trouble: Texts.ending(device.reason)
    readonly property string situation: Texts.situation(device, session)
    readonly property bool marked: pickable && picked

    implicitHeight: content.implicitHeight + 16
    activeFocusOnTab: pickable
    Keys.onSpacePressed: chosen()
    Keys.onReturnPressed: chosen()
    Keys.onEnterPressed: chosen()
    Accessible.role: pickable ? Accessible.RadioButton : Accessible.ListItem
    Accessible.name: name
    Accessible.description: situation
    Accessible.checkable: pickable
    Accessible.checked: picked
    Accessible.onPressAction: if (pickable) chosen()

    Rectangle {
        anchors { fill: parent; leftMargin: -12; rightMargin: -12 }
        radius: 14
        color: root.marked ? Theme.picked : "transparent"
        border.width: 2
        border.color: root.activeFocus ? Theme.accent : "transparent"
    }
    TapHandler {
        enabled: root.pickable
        onTapped: root.chosen()
    }
    HoverHandler {
        enabled: root.pickable
        cursorShape: Qt.PointingHandCursor
    }

    GridLayout {
        id: content
        anchors { left: parent.left; right: parent.right; verticalCenter: parent.verticalCenter }
        columns: 3
        columnSpacing: 12
        rowSpacing: 0

        // A mesma tela da mesa, em miniatura: em pé ou deitada, acesa quando conectada.
        Item {
            Layout.preferredWidth: 28
            Layout.preferredHeight: 28
            Rectangle {
                id: glyph
                readonly property bool upright: (root.session?.screen.height ?? 0) > (root.session?.screen.width ?? 0)
                anchors.centerIn: parent
                width: upright ? 19 : 28
                height: upright ? 28 : 19
                radius: 5
                gradient: Gradient {
                    orientation: Gradient.Horizontal
                    GradientStop { position: 0; color: root.connected ? Theme.gradientStart : Theme.muted }
                    GradientStop { position: 1; color: root.connected ? Theme.gradientEnd : Theme.muted }
                }
                Rectangle {
                    anchors.fill: parent
                    anchors.margins: 3
                    radius: 2
                    color: root.marked ? Theme.picked : Theme.window
                }
            }
            // O mesmo sinal do ícone da bandeja; o texto diz o que está em uso.
            Rectangle {
                anchors { horizontalCenter: glyph.right; verticalCenter: glyph.top }
                width: 11
                height: 11
                radius: 5.5
                color: Theme.danger
                border.width: 2
                border.color: root.marked ? Theme.picked : Theme.window
                visible: Texts.inUse(root.session) !== ""
            }
        }
        Text {
            Layout.fillWidth: true
            text: root.name
            textFormat: Text.PlainText // nome escolhido no aparelho
            color: Theme.text
            font.pixelSize: Theme.body
            font.weight: Font.DemiBold
            elide: Text.ElideRight
        }
        PillButton {
            objectName: root.command + "-" + root.device.key
            visible: root.device.status !== "absent"
            small: true
            primary: root.device.status === "available"
            text: root.connected ? qsTr("Desconectar") : root.underway ? qsTr("Cancelar")
                : root.stuck ? qsTr("Tentar de novo") : qsTr("Conectar")
            Accessible.name: qsTr("%1: %2").arg(text).arg(root.name)
            onClicked: {
                Agent.call(root.command, { device: root.device.key })
                if (root.command === "connect")
                    root.connecting()
            }
            ClickGuard { subject: root.command }
        }
        Item { Layout.preferredWidth: 1 }
        Text {
            objectName: "situacao-de-" + root.device.key
            Layout.fillWidth: true
            Layout.columnSpan: 2
            visible: text
            text: root.situation
            color: Theme.muted
            font.pixelSize: Theme.small
            wrapMode: Text.Wrap
        }
        Item { visible: problem.visible; Layout.preferredWidth: 1 }
        Text {
            id: problem
            Layout.fillWidth: true
            Layout.columnSpan: 2
            visible: text
            text: root.trouble
            color: Theme.danger
            font.pixelSize: Theme.small
            wrapMode: Text.Wrap
        }
    }
}
