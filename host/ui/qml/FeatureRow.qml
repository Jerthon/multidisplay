// Uma função da sessão: nome, situação em texto e chave. A chave mostra o que está marcado, e o texto
// diz se está ligado agora. O conteúdo extra aparece quando ligada.
import QtQuick
import QtQuick.Layouts

ColumnLayout {
    id: root

    required property string device // a chave do aparelho
    required property string feature
    property var status: ({ state: "off", reason: "none", wanted: false })
    property string detail
    property string notice // aviso que vem antes da situação, como um pedido em aberto
    property var alternatives: [] // textos que tomam sozinhos o lugar de `detail`
    readonly property bool on: status.state === "on"
    readonly property bool paused: status.wanted && status.state === "off"
    default property alias extra: extraArea.data

    function set(value) {
        Agent.call("set_feature", { device: device, feature: feature, on: value })
    }

    spacing: 8

    RowLayout {
        Layout.fillWidth: true
        spacing: 12
        ColumnLayout {
            Layout.fillWidth: true
            spacing: 1
            Text {
                text: Texts.names[root.feature]
                color: Theme.text
                font.pixelSize: Theme.body
                font.weight: Font.DemiBold
            }
            Text {
                id: situation
                Layout.fillWidth: true
                // Já com a altura do maior deles: com a lista andando sozinha, o clique em uma chave
                // cairia na vizinha.
                Layout.minimumHeight: {
                    let tallest = 0
                    for (let i = 0; root.on && i < spares.count; ++i)
                        tallest = Math.max(tallest, spares.itemAt(i)?.implicitHeight ?? 0)
                    return tallest
                }
                objectName: "situacao-" + root.feature
                text: root.notice || (root.on && root.detail ? root.detail : Texts.featureState(root.status, root.feature))
                color: Theme.muted
                font.pixelSize: Theme.small
                wrapMode: Text.Wrap
            }
            Repeater {
                id: spares
                model: root.alternatives.length
                delegate: Text {
                    required property int index
                    visible: false // só para medir
                    width: situation.width
                    text: root.alternatives[index]
                    font: situation.font
                    wrapMode: Text.Wrap
                }
            }
        }
        SwitchPill {
            objectName: "chave-" + root.feature
            on: root.on || root.paused || root.status.state === "requested"
            paused: root.paused
            enabled: root.status.state !== "unavailable"
            Accessible.name: Texts.names[root.feature]
            Accessible.description: Texts.featureState(root.status, root.feature)
            onRequested: value => root.set(value)
        }
    }
    // Uma falha não se resolve sozinha, e desligar para ligar de novo não seria óbvio.
    PillButton {
        objectName: "tentar-" + root.feature
        small: true
        visible: root.paused && ["sensor_busy", "internal", "unsupported"].includes(root.status.reason)
        text: qsTr("Tentar de novo")
        Accessible.name: qsTr("Tentar ligar de novo: %1").arg(Texts.names[root.feature])
        onClicked: root.set(true)
    }
    ColumnLayout {
        id: extraArea
        Layout.fillWidth: true
        visible: root.on && children.length > 0
        spacing: 8
    }
}
