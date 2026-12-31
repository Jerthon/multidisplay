// Botão em pílula. `primary` é reservado à ação principal da tela, como conectar um aparelho.
import QtQuick
import QtQuick.Controls.Basic

Button {
    id: control

    property bool primary: false
    property bool danger: false
    property bool small: false // dentro de uma lista ou de um painel

    readonly property color ink: danger ? Theme.danger : Theme.accent

    implicitHeight: small ? 32 : 40
    leftPadding: small ? 14 : 22
    rightPadding: leftPadding
    font.pixelSize: Theme.body
    font.weight: Font.DemiBold
    Accessible.name: text
    Keys.onReturnPressed: click()
    Keys.onEnterPressed: click()

    contentItem: Text {
        text: control.text
        font: control.font
        color: control.primary ? Theme.accentInk : control.ink
        opacity: control.enabled ? 1 : 0.5
        horizontalAlignment: Text.AlignHCenter
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
    }
    background: Rectangle {
        radius: height / 2
        color: control.primary ? control.ink : "transparent"
        border.width: control.primary ? 0 : 1.5
        border.color: control.ink
        opacity: control.enabled ? (control.down ? 0.8 : 1) : 0.4

        // Foco visível mesmo sobre o botão preenchido.
        Rectangle {
            anchors.fill: parent
            anchors.margins: -4
            radius: height / 2
            color: "transparent"
            border.width: 2
            border.color: Theme.accent
            visible: control.visualFocus
        }
    }
}
