// A tela de um aparelho na mesa, com o arraste, as setas e as marcas do encaixe.
import QtQuick

Item {
    id: root

    required property var desk // a Desk que a cria; dizer o tipo fecharia um ciclo, que o Qt 6.10 recusa
    required property var info // como em Desk.tablets

    readonly property bool picked: info.key === desk.picked
    readonly property bool choosing: held !== null || pause.running
    readonly property bool waiting: wanted !== null && !choosing
    readonly property bool moving: held !== null || wanted !== null
    // Lugar mostrado agora, com os nomes do canal do agente. Vazio se a tela não encosta em nenhuma.
    readonly property var spot: held ?? wanted ?? DeskGeometry.spotOf(actual, neighbors)

    property var held: null   // sob o dedo ou o mouse
    property var wanted: null // escolhido e ainda não visto no sistema

    // Quem está em evidência fica por cima, para nunca ser arrastado por trás de outra.
    z: picked ? 1 : 0
    onPickedChanged: if (picked) desk.current = root
    Component.onCompleted: if (picked) desk.current = root
    Component.onDestruction: if (desk.current === root) desk.current = null

    // Leva a tela a um lugar. O desenho muda já; a posição de verdade chega em seguida.
    function put(next) {
        pause.stop()
        const before = DeskGeometry.spotOf(actual, neighbors)
        wanted = same(DeskGeometry.areaAt(next, size, neighbors), actual) ? null : next
        if (!wanted)
            return
        patience.restart()
        desk.moved(info.key, next, before)
    }
    function same(a, b) {
        return Math.abs(a.x - b.x) <= 2 && Math.abs(a.y - b.y) <= 2
    }

    // As outras telas em que esta pode encostar: os monitores e as dos outros aparelhos.
    readonly property var neighbors: {
        const found = desk.monitors.slice()
        for (const other of desk.tablets) {
            const area = other.open && other.key !== info.key ? desk.systemArea(other.output) : null
            if (area)
                found.push({ name: other.alias, label: other.name, area: area, tablet: other.key })
        }
        return found
    }
    readonly property size size: desk.sizeOf(info)
    readonly property rect actual: desk.areas[info.key] ?? Qt.rect(0, 0, 0, 0)
    readonly property rect area: held || wanted ? DeskGeometry.areaAt(held ?? wanted, size, neighbors) : actual
    onActualChanged: if (wanted && !pause.running && same(actual, area)) wanted = null

    // Onde ela está, em palavras.
    readonly property string whereabouts: {
        const neighbor = neighbors.find(each => each.name === spot.neighbor)
        return Texts.spot(spot, neighbor?.tablet ? qsTr("da tela de %1").arg(neighbor.label)
            : neighbor && desk.severalMonitors ? qsTr("do monitor %1").arg(neighbor.label) : qsTr("do computador"))
    }

    // Entre uma seta e outra ninguém quer a área de trabalho mudando a cada passo.
    Timer {
        id: pause
        interval: 700
        onTriggered: root.put(root.wanted)
    }
    // Se o sistema não levou a tela, o desenho volta para onde ela está de verdade.
    Timer {
        id: patience
        interval: 4000
        onTriggered: if (!pause.running) root.wanted = null
    }
    readonly property bool movable: info.movable
    onMovableChanged: forget()
    // Com a saída de um aparelho, este item passa a desenhar o seguinte.
    readonly property string key: info.key
    onKeyChanged: forget()
    function forget() {
        pause.stop()
        held = null
        wanted = null
    }

    // O trecho em que as telas se tocam, por onde o ponteiro atravessa.
    Repeater {
        model: root.info.open ? root.neighbors.length : 0
        delegate: Rectangle {
            required property int index
            readonly property rect mine: Qt.rect(tablet.x - root.desk.gap, tablet.y - root.desk.gap,
                                                 tablet.width + 2 * root.desk.gap, tablet.height + 2 * root.desk.gap)
            readonly property rect at: root.desk.drawn(root.neighbors[index]?.area ?? Qt.rect(0, 0, 0, 0))
            readonly property point from: Qt.point(Math.max(at.x, mine.x), Math.max(at.y, mine.y))
            readonly property real across: Math.min(at.x + at.width, mine.x + mine.width) - from.x
            readonly property real down: Math.min(at.y + at.height, mine.y + mine.height) - from.y
            readonly property bool upright: down > across
            readonly property real thickness: root.held ? 8 : 4
            // Duas telas que só se encostam têm uma dessas medidas igual a zero.
            visible: Math.abs(Math.min(across, down)) <= 1 && Math.max(across, down) > 0
                && !root.desk.moving.includes(root.neighbors[index]?.tablet)
            x: upright ? from.x - thickness / 2 : from.x + 2 * root.desk.stroke
            y: upright ? from.y + 2 * root.desk.stroke : from.y - thickness / 2
            width: upright ? thickness : Math.max(0, across - 4 * root.desk.stroke)
            height: upright ? Math.max(0, down - 4 * root.desk.stroke) : thickness
            radius: thickness / 2
            color: Theme.accent
        }
    }

    // Duas marcas, uma em cada ponta do conjunto, na linha em que o ímã alinhou as telas.
    Repeater {
        id: marks
        readonly property var neighbor: root.neighbors.find(each => each.name === root.held?.neighbor)
        readonly property rect theirs: neighbor ? root.desk.drawn(neighbor.area) : Qt.rect(0, 0, 0, 0)
        readonly property rect mine: root.desk.drawn(root.area)
        readonly property bool level: root.held?.side === "right" || root.held?.side === "left"
        readonly property real along: (level ? mine.y : mine.x)
            + (level ? mine.height : mine.width) * ({ start: 0, center: 0.5, end: 1 })[root.held?.align ?? "start"]
        model: neighbor && root.held?.shift === 0
            ? [(level ? Math.min(theirs.x, mine.x) : Math.min(theirs.y, mine.y)) - 18,
               (level ? Math.max(theirs.x + theirs.width, mine.x + mine.width)
                      : Math.max(theirs.y + theirs.height, mine.y + mine.height)) + 4]
            : []
        delegate: Rectangle {
            required property real modelData
            objectName: "alinhamento"
            x: marks.level ? modelData : marks.along - 1
            y: marks.level ? marks.along - 1 : modelData
            width: marks.level ? 14 : 2
            height: marks.level ? 2 : 14
            radius: 1
            color: Theme.accent
        }
    }

    Rectangle {
        id: tablet
        objectName: "tela-" + root.info.alias

        readonly property rect at: root.desk.drawn(root.area)

        x: at.x + root.desk.gap
        y: at.y + root.desk.gap
        width: at.width - 2 * root.desk.gap
        height: at.height - 2 * root.desk.gap
        radius: root.desk.stroke * 2
        enabled: root.info.key !== ""
        activeFocusOnTab: true
        onActiveFocusChanged: if (activeFocus) root.desk.chosen(root.info.key)
        gradient: Gradient {
            orientation: Gradient.Horizontal
            GradientStop { position: 0; color: root.info.open ? Theme.gradientStart : Theme.line }
            GradientStop { position: 1; color: root.info.open ? Theme.gradientEnd : Theme.line }
        }
        // Curta durante o arraste: é ela que dá a sensação de a tela ser puxada até o encaixe.
        Behavior on x { NumberAnimation { duration: root.held ? 60 : Theme.motion; easing.type: Easing.OutCubic } }
        Behavior on y { NumberAnimation { duration: root.held ? 60 : Theme.motion; easing.type: Easing.OutCubic } }

        Accessible.role: Accessible.Button
        Accessible.name: root.info.name
        Accessible.description: root.movable
            ? qsTr("Fica %1. Use as setas para mudá-la de lugar.").arg(root.whereabouts) : ""
        Keys.enabled: root.movable
        Keys.onLeftPressed: step("left")
        Keys.onRightPressed: step("right")
        Keys.onUpPressed: step("above")
        Keys.onDownPressed: step("below")
        Keys.onReturnPressed: if (pause.running) root.put(root.wanted)
        Keys.onEnterPressed: if (pause.running) root.put(root.wanted)
        Keys.onEscapePressed: event => {
            event.accepted = pause.running
            if (pause.running) {
                pause.stop()
                root.wanted = null
            }
        }
        function step(direction) {
            root.wanted = DeskGeometry.next(root.spot, root.size, root.neighbors, direction)
            pause.restart()
        }

        Rectangle {
            anchors.fill: parent
            anchors.margins: root.desk.stroke
            radius: root.desk.stroke
            color: root.picked && root.desk.tablets.length > 1 ? Theme.picked : Theme.window

            Column {
                anchors.centerIn: parent
                width: parent.width - 8
                Text {
                    width: parent.width
                    text: root.info.name
                    textFormat: Text.PlainText // nome escolhido no aparelho
                    visible: tablet.height > 34
                    color: root.info.open ? Theme.text : Theme.muted
                    font.pixelSize: Theme.body
                    font.weight: Font.DemiBold
                    // Com várias telas, cada uma fica pequena, e um nome pela metade ainda distingue.
                    fontSizeMode: Text.HorizontalFit
                    minimumPixelSize: 9
                    horizontalAlignment: Text.AlignHCenter
                    elide: Text.ElideRight
                }
                Text {
                    width: parent.width
                    text: root.info.caption
                    visible: text && tablet.height > 70 && implicitWidth <= width
                    color: Theme.muted
                    font.pixelSize: Theme.small
                    horizontalAlignment: Text.AlignHCenter
                }
            }
        }
        // Por dentro: por fora, o anel passaria por cima da tela em que ela encosta.
        Rectangle {
            anchors.fill: parent
            anchors.margins: root.desk.stroke + 2
            radius: root.desk.stroke
            color: "transparent"
            border.width: 2
            border.color: Theme.accent
            visible: tablet.activeFocus
        }
        HoverHandler {
            cursorShape: !root.movable ? Qt.ArrowCursor : drag.active ? Qt.ClosedHandCursor : Qt.OpenHandCursor
        }
        // Já ao encostar nela, e não ao soltar: quem arrasta outra tela quer ver a dela em evidência.
        TapHandler {
            onPressedChanged: if (pressed) root.desk.chosen(root.info.key)
        }
        DragHandler {
            id: drag
            property rect start
            target: null
            enabled: root.movable
            onActiveChanged: {
                if (active) {
                    pause.stop()
                    start = root.area
                    follow()
                } else if (root.held) {
                    const next = root.held
                    root.held = null
                    root.put(next)
                }
            }
            onActiveTranslationChanged: if (active) follow()
            // Desde onde a pessoa segurou: `activeTranslation` não conta o caminho feito até o arraste
            // valer, e em um movimento rápido a tela ficaria para trás do mouse.
            function follow() {
                const from = centroid.scenePressPosition, to = centroid.scenePosition
                const free = Qt.rect(start.x + (to.x - from.x) / root.desk.ratio,
                                     start.y + (to.y - from.y) / root.desk.ratio, start.width, start.height)
                root.held = DeskGeometry.nearest(free, root.neighbors, 14 / root.desk.ratio)
            }
        }
    }
}
