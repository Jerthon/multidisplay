// Os aparelhos encontrados, cada um com o botão que o conecta ou não, e como trazer mais um.
import QtQuick
import QtQuick.Layouts

ColumnLayout {
    id: root

    required property var agent
    property string picked // o aparelho em evidência
    signal chosen(string key)
    signal connecting()

    // Um pareado que não está à vista fica só na aba Aparelhos, a não ser que haja algo a explicar.
    readonly property var devices: agent.devices.filter(
        device => device.status !== "absent" || Texts.ending(device.reason))
    readonly property var nobody: ({ key: "", port: "", name: "", status: "absent", reason: "none", paired: false })
    readonly property bool connected: agent.sessions.length > 0
    readonly property bool hasNetwork: agent.address !== ""
    readonly property string failure: Texts.ending(agent.reason)
    property bool choosing: false // a lista de redes só aparece quando faz falta

    spacing: 6

    Text {
        Layout.fillWidth: true
        Layout.bottomMargin: 4
        text: root.devices.length > 0 ? qsTr("Aparelhos encontrados") : qsTr("Conecte um aparelho")
        color: Theme.text
        font.family: Theme.heading
        font.pixelSize: Theme.title
        font.weight: Font.Bold
        wrapMode: Text.Wrap
    }
    Text {
        Layout.fillWidth: true
        Layout.bottomMargin: 6
        visible: root.devices.length === 0
        text: root.agent.usb
            ? qsTr("Ligue um aparelho Android com um cabo de dados e ele aparece aqui. Se nada aparecer, troque o cabo ou a porta. Para iPhone e iPad, use o Wi-Fi.")
            : root.agent.system === "windows"
            ? qsTr("Deixe o aparelho na mesma rede deste computador. Para usar o cabo, ligue-o e ative no aparelho o Tethering USB ou, no iPhone, o Acesso Pessoal: a rede do cabo aparece entre as opções.")
            : qsTr("O acesso USB não está funcionando neste computador. Veja o diagnóstico em Ajustes.")
        color: Theme.muted
        font.pixelSize: Theme.body
        wrapMode: Text.Wrap
    }
    // Pela quantidade, e não pela lista: um estado novo a cada segundo recriaria as linhas, com o foco
    // e o clique em andamento.
    Repeater {
        model: root.devices.length
        delegate: DeviceRow {
            required property int index
            Layout.fillWidth: true
            device: root.devices[index] ?? root.nobody
            session: root.agent.sessions.find(each => each.device.id === device.key) ?? null
            pickable: root.agent.sessions.length > 1 && session !== null
            picked: device.key === root.picked
            onChosen: root.chosen(device.key)
            onConnecting: root.connecting()
        }
    }

    PillButton {
        objectName: "conectar-wifi"
        Layout.topMargin: 6
        Layout.fillWidth: true
        small: root.connected
        text: root.connected ? qsTr("Conectar mais um por Wi-Fi") : qsTr("Conectar por Wi-Fi")
        onClicked: root.hasNetwork ? Agent.call("open_pairing") : root.choosing = !root.choosing
    }
    Text {
        objectName: "falha-na-rede"
        Layout.fillWidth: true
        visible: text
        text: root.failure
        color: Theme.danger
        font.pixelSize: Theme.small
        wrapMode: Text.Wrap
    }
    Text {
        Layout.fillWidth: true
        visible: !root.connected || (root.choosing && !root.hasNetwork)
        text: root.hasNetwork
            ? qsTr("Um aparelho já pareado dispensa o código: com o MultiDisplay aberto nele, aparece nesta lista. Este computador está em %1.").arg(root.agent.address)
            : qsTr("O computador e o aparelho precisam estar na mesma rede. Não é preciso internet.")
        color: Theme.muted
        font.pixelSize: Theme.small
        wrapMode: Text.Wrap
    }
    Choice {
        Layout.topMargin: 6
        Layout.fillWidth: true
        visible: root.choosing && !root.hasNetwork && root.agent.interfaces.length > 0
        label: qsTr("Qual destas redes o aparelho usa?")
        options: root.agent.interfaces.map(item => ({
            value: item.name,
            text: Texts.network(item)
        }))
        onChosen: value => Agent.call("set_settings", { networkInterface: value }, () => Agent.call("open_pairing"))
    }
    Text {
        Layout.fillWidth: true
        visible: root.choosing && !root.hasNetwork && root.agent.interfaces.length === 0
        text: qsTr("Este computador não está em nenhuma rede local. Conecte-se à rede do aparelho ou use o cabo USB.")
        color: Theme.danger
        font.pixelSize: Theme.small
        wrapMode: Text.Wrap
    }
}
