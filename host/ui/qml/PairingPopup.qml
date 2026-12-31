// Pareamento: QR Code de uso único, endereço para digitar e a conferência final neste computador.
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

Popup {
    id: root

    required property var pairing
    required property string address
    signal answered() // a pessoa aceitou o aparelho

    modal: true
    focus: true
    closePolicy: Popup.CloseOnEscape
    padding: 28
    anchors.centerIn: parent
    width: Math.min(parent.width - 40, 440)
    // Pelo cabo não há QR Code; a janela só aparece quando há algo a responder.
    visible: Agent.ready && (pairing.asking || (pairing.open && pairing.uri !== ""))
    // Fechar vale como recusa: nenhuma pergunta fica aberta no agente.
    onClosed: if (pairing.asking) Agent.call("answer_pairing", { accepted: false })
              else if (pairing.open) Agent.call("close_pairing")

    Overlay.modal: Rectangle { color: Qt.rgba(0.03, 0.1, 0.22, 0.55) }
    background: Rectangle { radius: 20; color: Theme.window; border.width: Theme.dark ? 1 : 0; border.color: Theme.line }

    contentItem: ColumnLayout {
        spacing: 14
        Text {
            Layout.fillWidth: true
            text: root.pairing.asking ? qsTr("Parear com %1?").arg(root.pairing.name) : qsTr("Leia com o MultiDisplay do aparelho")
            // O nome vem de quem ainda não é confiável: como marcação, mudaria a aparência da pergunta
            // ou faria esta janela buscar uma imagem na rede.
            textFormat: Text.PlainText
            color: Theme.text
            font.family: Theme.heading
            font.pixelSize: Theme.title
            font.weight: Font.Bold
            wrapMode: Text.Wrap
        }

        QrCode {
            objectName: "qr"
            Layout.alignment: Qt.AlignHCenter
            Layout.preferredWidth: 340
            Layout.preferredHeight: 340
            visible: !root.pairing.asking
            text: root.pairing.asking ? "" : root.pairing.uri
            Accessible.role: Accessible.Graphic
            Accessible.name: qsTr("QR Code de pareamento. Se preferir, digite no aparelho o endereço %1.").arg(root.address)
        }
        Text {
            Layout.fillWidth: true
            visible: !root.pairing.asking
            text: qsTr("Vale por mais %1 s. Sem câmera, escolha o computador na lista do aparelho ou digite <b>%2</b>.").arg(root.pairing.secondsLeft).arg(root.address)
            textFormat: Text.StyledText
            color: Theme.muted
            font.pixelSize: Theme.body
            wrapMode: Text.Wrap
        }

        Text {
            Layout.fillWidth: true
            visible: root.pairing.asking && root.pairing.code !== ""
            text: root.pairing.code.slice(0, 3) + " " + root.pairing.code.slice(3)
            color: Theme.accent
            font.family: Theme.heading
            font.pixelSize: 44
            font.weight: Font.Bold
            font.letterSpacing: 4
            horizontalAlignment: Text.AlignHCenter
            Accessible.name: qsTr("Código %1").arg(root.pairing.code.split("").join(" "))
        }
        Text {
            Layout.fillWidth: true
            visible: root.pairing.asking
            text: root.pairing.code !== ""
                ? qsTr("Confira se o aparelho mostra o mesmo número. Se for diferente, recuse: outra pessoa pode estar tentando se conectar.")
                : qsTr("O aparelho leu o QR Code desta tela. Parear não liga câmera, microfone nem toque.")
            color: Theme.muted
            font.pixelSize: Theme.body
            wrapMode: Text.Wrap
        }
        RowLayout {
            Layout.alignment: Qt.AlignRight
            spacing: 8
            PillButton {
                text: root.pairing.asking ? qsTr("Recusar") : qsTr("Cancelar")
                onClicked: root.close()
            }
            PillButton {
                objectName: "parear"
                visible: root.pairing.asking
                primary: true
                text: root.pairing.code !== "" ? qsTr("O número é igual") : qsTr("Parear")
                onClicked: {
                    Agent.call("answer_pairing", { accepted: true })
                    root.answered()
                }
            }
        }
    }
}
