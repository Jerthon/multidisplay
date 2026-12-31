// Escolha única entre poucas opções, todas visíveis. As setas do teclado percorrem as opções.
import QtQuick
import QtQuick.Controls.Basic

FocusScope {
    id: root

    property string label
    property var options: [] // [{ value, text }]
    property var value
    signal chosen(var value)

    function step(delta) {
        const now = options.findIndex(option => option.value === value)
        const next = options[Math.max(0, Math.min(options.length - 1, now + delta))]
        if (next && next.value !== value)
            chosen(next.value)
    }

    // Largura de tudo em uma linha só. Com menos espaço, o que não couber passa para a de baixo.
    implicitWidth: {
        let total = 0
        for (let i = 0; i < buttons.count; ++i)
            total += (i > 0 ? flow.spacing : 0) + (buttons.itemAt(i)?.implicitWidth ?? 0)
        return total
    }
    implicitHeight: flow.y + flow.implicitHeight
    Accessible.role: Accessible.Grouping
    Accessible.name: label

    Text {
        id: caption
        text: root.label
        color: Theme.muted
        font.pixelSize: Theme.small
        visible: text
    }
    Flow {
        id: flow
        y: caption.visible ? caption.implicitHeight + 6 : 0
        width: root.width
        spacing: 6

        Repeater {
            id: buttons
            model: root.options
            delegate: RadioButton {
                id: option

                required property var modelData
                required property int index
                readonly property bool selected: modelData.value === root.value

                objectName: "opcao-" + modelData.value
                text: modelData.text
                checked: selected
                focus: selected || (index === 0 && !root.options.some(o => o.value === root.value))
                activeFocusOnTab: focus
                padding: 0
                leftPadding: 14
                rightPadding: 14
                implicitHeight: 32
                font.pixelSize: Theme.body
                font.weight: selected ? Font.DemiBold : Font.Normal
                onClicked: if (!selected) root.chosen(modelData.value)
                // Clicar não muda a seleção sozinho: ela segue o estado confirmado pelo agente.
                onToggled: checked = Qt.binding(() => selected)
                Keys.onLeftPressed: root.step(-1)
                Keys.onRightPressed: root.step(1)

                indicator: null
                contentItem: Text {
                    text: option.text
                    font: option.font
                    color: option.selected ? Theme.accentInk : Theme.text
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                }
                background: Rectangle {
                    radius: height / 2
                    color: option.selected ? Theme.accent : "transparent"
                    border.width: option.visualFocus ? 2 : 1
                    border.color: option.visualFocus ? Theme.text : (option.selected ? Theme.accent : Theme.line)
                }
            }
        }
    }
}
