// O que está ligado em um aparelho, com que qualidade, e a chave de cada função.
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

ColumnLayout {
    id: root

    required property var session
    property string system: "linux" // o deste computador
    property bool named: false // com mais de um conectado, o painel diz de quem é
    readonly property string device: session.device.id
    readonly property var names: session.names // com que os programas veem os dispositivos dele
    readonly property var features: session.features

    // A câmera de outro aparelho não aparece sem que alguém peça.
    onDeviceChanged: previewButton.open = false

    // A imagem da tela dele: tamanho e ritmo ou, quando está reduzida, por quê.
    function picture(cause) {
        return cause !== "none" ? qsTr("Imagem reduzida. %1").arg(Texts.reason(cause))
            : qsTr("Ligado. %1 a %2 imagens por segundo.").arg(Texts.size(session.quality.video)).arg(session.quality.fps)
    }

    spacing: 14

    Text {
        objectName: "titulo-do-painel"
        Layout.fillWidth: true
        visible: root.named
        text: root.session.device.name
        textFormat: Text.PlainText // nome escolhido no aparelho
        color: Theme.text
        font.family: Theme.heading
        font.pixelSize: 16
        font.weight: Font.Bold
        elide: Text.ElideRight
    }

    FeatureRow {
        Layout.fillWidth: true
        device: root.device
        feature: "screen"
        status: root.features.screen
        detail: root.session.quality.fps ? root.picture(root.session.quality.cause) : ""
        alternatives: ["none", "congestion", "thermal", "performance"].map(root.picture)
        notice: root.session.screenPhase === "asking"
            ? (root.system === "macos" ? qsTr("Responda à janela do macOS para permitir a gravação da tela.")
                : qsTr("Responda à janela do sistema. Para usar o toque, permita também a interação remota."))
            : root.system === "macos" && status.reason === "permission_denied"
            ? qsTr("Desligado. Em Ajustes do Sistema > Privacidade e Segurança > Gravação do Áudio do Sistema e da Tela, ligue o MultiDisplay. Depois, encerre-o e abra de novo.") : ""
    }
    FeatureRow {
        Layout.fillWidth: true
        device: root.device
        feature: "touch"
        status: root.features.touch
        detail: qsTr("Ligado. O aparelho controla a tela dele.")
        notice: root.system === "macos" && status.reason === "permission_denied"
            ? qsTr("Desligado. Em Ajustes do Sistema > Privacidade e Segurança > Acessibilidade, ligue o MultiDisplay e marque o toque de novo.") : ""
    }
    FeatureRow {
        Layout.fillWidth: true
        device: root.device
        feature: "playback"
        status: root.features.playback
        detail: root.names.speakers ? qsTr("Ligado. Escolha “%1” como saída de som.").arg(root.names.speakers)
            : qsTr("Ligado. O aparelho toca o som deste computador. Para ouvir só nele, abaixe o volume aqui.")
        PillButton {
            small: true
            text: qsTr("Testar som")
            onClicked: Agent.call("test_tone", { device: root.device })
        }
    }
    FeatureRow {
        Layout.fillWidth: true
        device: root.device
        feature: "microphone"
        status: root.features.microphone
        notice: root.features.microphone.state === "unavailable" && !root.names.microphone
            ? qsTr("Indisponível. Falta um cabo de áudio virtual neste computador. Vá a Ajustes e escolha Verificar computador.") : ""
        detail: qsTr("Ligado. Escolha “%1” no programa.").arg(root.names.microphone)
        ProgressBar {
            id: meter
            objectName: "nivel-da-voz"
            Layout.fillWidth: true
            value: root.features.microphone.state === "on" ? Agent.levels[root.device] ?? 0 : 0
            Accessible.name: qsTr("Nível da voz")
            background: Rectangle { implicitHeight: 6; radius: 3; color: Theme.line }
            contentItem: Item {
                Rectangle {
                    width: meter.visualPosition * parent.width
                    height: parent.height
                    radius: 3
                    color: Theme.accent
                }
            }
        }
    }
    FeatureRow {
        Layout.fillWidth: true
        device: root.device
        feature: "camera"
        status: root.features.camera
        notice: root.features.camera.state !== "unavailable" || root.names.camera ? ""
            : root.system === "windows" ? qsTr("Indisponível. A câmera virtual precisa do Windows 11.")
            : qsTr("Indisponível neste sistema.")
        // Alguns programas podem não a mostrar, e pareceria que ela não funciona.
        detail: qsTr("Ligado. Escolha “%1” no programa.").arg(root.names.camera)
            + (root.session.cameraReachesAll ? "" : " " + qsTr("Se ela não estiver na lista, vá a Ajustes e escolha Verificar computador."))
        RowLayout {
            spacing: 8
            PillButton {
                id: previewButton
                objectName: "previa"
                property bool open: false
                small: true
                text: open ? qsTr("Fechar prévia") : qsTr("Ver prévia")
                onClicked: open = !open
            }
            PillButton {
                small: true
                text: root.session.camera.front ? qsTr("Usar a traseira") : qsTr("Usar a frontal")
                visible: root.session.device.frontCamera && root.session.device.backCamera
                onClicked: Agent.call("set_camera", { device: root.device, front: !root.session.camera.front,
                                                      maxHeight: root.session.camera.maxHeight })
            }
        }
        CameraPreview {
            Layout.fillWidth: true
            Layout.preferredHeight: width * 9 / 16
            visible: active
            node: root.names.cameraNode
            active: previewButton.open && root.features.camera.state === "on" && root.Window.visibility !== Window.Hidden
            Accessible.name: qsTr("Prévia da câmera, visível só aqui")
        }
    }
}
