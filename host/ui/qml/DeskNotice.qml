// A linha abaixo da mesa: o que está acontecendo com a tela em evidência e o que dá para fazer. A
// altura é fixa, porque a mesa não pode pular a cada mensagem.
import QtQuick
import QtQuick.Layouts

Rectangle {
    id: root

    required property Desk desk
    property bool pending: false   // escala ou orientação esperando a confirmação
    property bool asking: false    // o sistema espera a autorização da pessoa
    property bool misplaced: false // o sistema não deixou a tela no lugar pedido
    property bool mirrored: false  // a tela repete a do computador e não tem lugar na mesa
    property bool undoable: false
    signal canceled()
    signal applied()
    signal undone()

    readonly property bool several: desk.tablets.length > 1
    readonly property bool idle: !desk.choosing && !desk.waiting && !pending
    readonly property bool refused: idle && misplaced
    readonly property bool done: idle && !misplaced && !mirrored && undoable && desk.movable

    implicitHeight: 56
    radius: 14
    color: pending || refused || mirrored || done ? Theme.surface : "transparent"

    RowLayout {
        anchors { fill: parent; leftMargin: root.color.a > 0 ? 18 : 0; rightMargin: 10 }
        spacing: 10
        Text {
            objectName: "aviso-da-mesa"
            Layout.fillWidth: true
            textFormat: Text.PlainText // traz nomes escolhidos nos aparelhos
            text: {
                const place = root.desk.whereabouts
                const name = root.desk.current?.info.name ?? ""
                if (root.asking)
                    return root.several ? qsTr("Autorize a tela de %1 na janela do sistema.").arg(name)
                        : qsTr("Autorize a tela do aparelho na janela do sistema.")
                if (root.pending)
                    return qsTr("Falta aplicar. As janelas abertas podem mudar de tamanho.")
                if (root.mirrored)
                    return qsTr("O aparelho repete a tela do computador. Para usá-lo como segunda tela, aperte Windows + P e escolha Estender.")
                if (root.refused)
                    return qsTr("O sistema não moveu a tela. Mude a posição nos ajustes de tela dele.")
                if (root.desk.choosing)
                    return qsTr("Vai ficar %1.").arg(place)
                if (root.desk.waiting)
                    return qsTr("Mudando a tela de lugar…")
                if (root.done)
                    return root.several ? qsTr("Agora a tela de %1 fica %2.").arg(name).arg(place)
                        : qsTr("Agora a tela do aparelho fica %1.").arg(place)
                if (!root.desk.movable)
                    return ""
                return root.several ? qsTr("Arraste as telas dos aparelhos para onde elas estão na sua mesa.")
                    : qsTr("Arraste a tela do aparelho para onde ela está na sua mesa.")
            }
            color: root.color.a > 0 ? Theme.text : Theme.muted
            font.pixelSize: Theme.body
            wrapMode: Text.Wrap
            maximumLineCount: 2
            elide: Text.ElideRight
        }
        PillButton { visible: root.pending; text: qsTr("Cancelar"); onClicked: root.canceled() }
        PillButton { objectName: "aplicar"; visible: root.pending; text: qsTr("Aplicar"); primary: true; onClicked: root.applied() }
        PillButton { objectName: "desfazer"; visible: root.done; text: qsTr("Desfazer"); onClicked: root.undone() }
        PillButton {
            objectName: "ajustes-do-sistema"
            visible: root.refused
            text: qsTr("Abrir ajustes")
            onClicked: Agent.call("open_display_settings")
        }
    }
}
