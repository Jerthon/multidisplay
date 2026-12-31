// Chave liga e desliga. Quem a usa sempre mostra a situação também em texto.
import QtQuick
import QtQuick.Controls.Basic

AbstractButton {
    id: control

    // A posição reflete o que o agente confirmou, e não o clique.
    property bool on: false
    // Marcada, mas parada por enquanto: a posição fica e a cor sai.
    property bool paused: false
    signal requested(bool value)

    implicitWidth: 52
    implicitHeight: 30
    opacity: enabled ? 1 : 0.4
    Accessible.role: Accessible.CheckBox
    Accessible.checkable: true
    Accessible.checked: on
    onClicked: requested(!on)
    Keys.onReturnPressed: click()

    background: Rectangle {
        radius: height / 2
        color: control.on && !control.paused ? Theme.accent : "transparent"
        border.width: 2
        border.color: control.on ? Theme.accent : Theme.muted

        Rectangle {
            width: 18
            height: 18
            radius: 9
            anchors.verticalCenter: parent.verticalCenter
            x: control.on ? parent.width - width - 6 : 6
            color: !control.on ? Theme.muted : control.paused ? Theme.accent : Theme.accentInk
            Behavior on x { NumberAnimation { duration: Theme.motion; easing.type: Easing.OutCubic } }
        }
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
