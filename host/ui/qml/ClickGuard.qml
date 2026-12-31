// Segura os cliques por um instante quando o que está embaixo muda sozinho: um que já estava a caminho
// era para o que havia ali antes, e poderia permitir um pedido ou ligar o microfone de outro aparelho.
import QtQuick

MouseArea {
    id: root

    property string subject // do que se trata agora
    onSubjectChanged: pause.restart()

    objectName: "guarda"
    anchors.fill: parent
    z: 1
    visible: pause.running

    Timer {
        id: pause
        interval: 500
        running: true
    }
}
