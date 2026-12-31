// Pedido feito em um aparelho: só a pessoa neste computador pode aceitar.
import QtQuick
import QtQuick.Layouts

Rectangle {
    id: root

    required property var request // { device, name, feature }

    function answer(approved) {
        Agent.call("answer_approval", { device: request.device, feature: request.feature, approved: approved })
    }

    implicitHeight: question.implicitHeight + 28
    radius: 14
    color: Theme.surface

    ColumnLayout {
        id: question
        anchors { left: parent.left; right: parent.right; top: parent.top; margins: 14 }
        spacing: 10
        Text {
            Layout.fillWidth: true
            text: root.request.feature === "touch"
                ? qsTr("%1 pede para controlar a tela dele por toque.").arg(root.request.name)
                : qsTr("%1 pede para ligar: %2.").arg(root.request.name).arg(Texts.names[root.request.feature])
            textFormat: Text.PlainText // nome escolhido no aparelho
            color: Theme.text
            font.pixelSize: Theme.body
            wrapMode: Text.Wrap
        }
        Text {
            Layout.fillWidth: true
            text: qsTr("Permitir vale também para as próximas conexões dele. Para mudar de ideia, vá a Aparelhos.")
            color: Theme.muted
            font.pixelSize: Theme.small
            wrapMode: Text.Wrap
        }
        RowLayout {
            spacing: 8
            PillButton {
                objectName: "permitir"
                text: qsTr("Permitir")
                primary: true
                onClicked: root.answer(true)
            }
            PillButton {
                text: qsTr("Recusar")
                onClicked: root.answer(false)
            }
        }
    }
    ClickGuard { subject: root.request.device + root.request.feature }
}
