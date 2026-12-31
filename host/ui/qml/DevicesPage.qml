// Aparelhos pareados, o que cada um pode fazer sem perguntar e a revogação do acesso.
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

ScrollView {
    id: root

    required property var agent
    readonly property var devices: agent.devices.filter(device => device.paired)
    property string revoking // aparelho que espera o segundo clique, que confirma a revogação

    contentWidth: availableWidth

    ColumnLayout {
        x: Theme.margin
        width: Math.min(root.availableWidth - 2 * Theme.margin, 640)
        spacing: 4

        Text {
            Layout.topMargin: Theme.margin
            Layout.bottomMargin: 10
            text: qsTr("Aparelhos pareados")
            color: Theme.text
            font.family: Theme.heading
            font.pixelSize: Theme.title
            font.weight: Font.Bold
        }
        Text {
            Layout.fillWidth: true
            visible: root.devices.length === 0
            text: qsTr("Nenhum aparelho pareado. Conecte um pela aba Conexões.")
            color: Theme.muted
            font.pixelSize: Theme.body
            wrapMode: Text.Wrap
        }
        // Pela quantidade, e não pela lista: um estado novo a cada segundo recriaria as linhas, com o
        // foco e o clique em andamento.
        Repeater {
            model: root.devices.length
            delegate: RowLayout {
                id: device
                required property int index
                readonly property var info: root.devices[index] ?? ({ key: "", name: "", pairedAt: 0, touchAllowed: false })
                readonly property bool asking: root.revoking === info.key
                Layout.fillWidth: true
                Layout.minimumHeight: 64
                spacing: 12
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 1
                    Text {
                        Layout.fillWidth: true
                        text: device.info.name
                        textFormat: Text.PlainText // nome escolhido no aparelho
                        color: Theme.text
                        font.pixelSize: Theme.body
                        font.weight: Font.DemiBold
                        elide: Text.ElideRight
                    }
                    Text {
                        Layout.fillWidth: true
                        text: device.asking ? qsTr("Revogar encerra a sessão e exige parear de novo.")
                            : qsTr("Pareado em %1").arg(new Date(device.info.pairedAt * 1000).toLocaleDateString(Qt.locale("pt_BR"), Locale.LongFormat))
                        color: device.asking ? Theme.danger : Theme.muted
                        font.pixelSize: Theme.small
                        wrapMode: Text.Wrap
                    }
                    Text {
                        Layout.fillWidth: true
                        visible: device.info.touchAllowed && !device.asking
                        text: qsTr("Pode controlar a tela dele por toque sem perguntar.")
                        color: Theme.muted
                        font.pixelSize: Theme.small
                        wrapMode: Text.Wrap
                    }
                }
                PillButton {
                    objectName: "perguntar"
                    visible: device.info.touchAllowed && !device.asking
                    text: qsTr("Voltar a perguntar")
                    Accessible.name: qsTr("Voltar a perguntar quando %1 pedir o toque").arg(device.info.name)
                    onClicked: Agent.call("ask_again", { device: device.info.key })
                }
                PillButton {
                    visible: device.asking
                    text: qsTr("Manter")
                    onClicked: root.revoking = ""
                }
                PillButton {
                    objectName: "revogar"
                    danger: true
                    text: device.asking ? qsTr("Revogar acesso") : qsTr("Revogar")
                    Accessible.name: qsTr("Revogar o acesso de %1").arg(device.info.name)
                    onClicked: {
                        const key = device.info.key
                        if (device.asking)
                            Agent.call("forget", { device: key })
                        // Encerrada a pergunta, ela não pode reaparecer se o aparelho parear de novo.
                        root.revoking = device.asking ? "" : key
                    }
                    // Um clique duplo não pode perguntar e confirmar de uma vez.
                    ClickGuard { subject: device.info.key + device.asking }
                }
            }
        }
    }
}
