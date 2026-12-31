// A mesa: os monitores como estão de verdade e as telas dos aparelhos encostadas neles, com o traço
// do logotipo. Arrastada, uma tela corre pela borda das outras e se prende às pontas e ao centro, como
// nos ajustes do sistema. As setas do teclado fazem o mesmo, de um alinhamento ao seguinte.
import QtQuick

Item {
    id: root

    // Os aparelhos: { key, name, alias, output, display, zoom, place, open, movable, caption }. `alias`
    // é como o agente se refere à tela dele, e `output`, como o sistema a chama, quando já se sabe.
    property var tablets: []
    property string picked // a chave do aparelho em evidência
    property var screens: Displays.screens

    signal chosen(string key)
    // A pessoa escolheu um lugar. `before` é onde a tela estava, para poder desfazer.
    signal moved(string key, var spot, var before)

    // A tela em evidência, e o que a linha de avisos diz dela.
    property Item current: null
    readonly property bool choosing: current?.choosing ?? false
    readonly property bool waiting: current?.waiting ?? false
    readonly property bool movable: current?.info.movable ?? false
    readonly property string output: current?.info.output ?? ""
    readonly property var spot: current?.spot ?? ({})
    readonly property string whereabouts: current?.whereabouts ?? ""
    function put(next) {
        current?.put(next)
    }

    readonly property var ghost: ({
        key: "", name: qsTr("Seu aparelho"), alias: "", output: "", display: { width: 1280, height: 800 },
        zoom: 1, place: {}, open: false, movable: false, caption: ""
    })
    readonly property var shown: tablets.length > 0 ? tablets : [ghost]

    // ---- As telas no sistema ----

    function systemArea(output) {
        for (let i = 0; output && i < screens.length; ++i) {
            const screen = screens[i]
            if (screen.name === output)
                return Qt.rect(screen.virtualX, screen.virtualY, screen.width, screen.height)
        }
        return null
    }
    function sizeOf(tablet) {
        const area = systemArea(tablet.output)
        return area ? Qt.size(area.width, area.height)
                    : Qt.size(tablet.display.width / tablet.zoom, tablet.display.height / tablet.zoom)
    }
    // Em texto, para a mesa só ser refeita quando um nome muda, e não a cada estado que chega.
    readonly property string outputs: tablets.map(tablet => tablet.output).filter(name => name).join("\n")
    readonly property var others: {
        const taken = outputs.split("\n")
        const found = []
        for (let i = 0; i < screens.length; ++i) {
            const screen = screens[i]
            if (!taken.includes(screen.name))
                found.push({ name: screen.name, label: screen.model || screen.name,
                             area: Qt.rect(screen.virtualX, screen.virtualY, screen.width, screen.height) })
        }
        return found
    }
    // A tela de um aparelho aparece no sistema um instante antes de o agente dizer o nome dela. Até lá,
    // a mesa fica como estava, para não mostrá-la como mais um monitor.
    property var monitors: [{ name: "", label: "", area: Qt.rect(0, 0, 1920, 1080) }]
    Binding on monitors {
        when: root.others.length > 0 && root.tablets.every(tablet => !tablet.open || tablet.output)
        value: root.others
        restoreMode: Binding.RestoreNone
    }
    readonly property bool severalMonitors: monitors.length > 1

    // Onde está a tela de cada aparelho, pela chave dele. Fechada, ela fica onde vai abrir, sem cobrir a
    // de outro.
    readonly property var areas: {
        const found = {}
        const taken = monitors.slice()
        const put = (tablet, area) => {
            found[tablet.key] = area
            taken.push({ name: tablet.alias, area: area })
        }
        for (const tablet of shown) {
            const area = systemArea(tablet.output)
            if (area)
                put(tablet, area)
        }
        for (const tablet of shown) {
            if (found[tablet.key])
                continue
            const size = sizeOf(tablet)
            const place = tablet.place.side ? tablet.place : { side: "right", align: "center" }
            const free = DeskGeometry.nearest(DeskGeometry.areaAt(place, size, taken), taken, 0)
            put(tablet, DeskGeometry.areaAt(free, size, taken))
        }
        return found
    }

    // ---- O desenho ----

    // Cabe nele todo lugar para onde uma tela possa ir: durante o arraste, o resto da mesa fica parado.
    readonly property rect frame: {
        let left = Infinity, top = Infinity, right = -Infinity, bottom = -Infinity
        const include = (area, across, down) => {
            left = Math.min(left, area.x - across)
            top = Math.min(top, area.y - down)
            right = Math.max(right, area.x + area.width + across)
            bottom = Math.max(bottom, area.y + area.height + down)
        }
        const all = Object.entries(areas).map(([key, area]) => ({ key, area }))
            .concat(monitors.map(monitor => ({ area: monitor.area })))
        for (const { key, area } of all) {
            include(area, 0, 0)
            if (!shown.some(tablet => tablet.key === key && tablet.movable))
                continue
            for (const other of all)
                if (other.key !== key)
                    include(other.area, area.width, area.height)
        }
        return Qt.rect(left, top, right - left, bottom - top)
    }
    readonly property real ratio: Math.min((width - 16) / frame.width, (height - 16) / frame.height)
    function drawn(rect) {
        return Qt.rect(width / 2 + (rect.x - frame.x - frame.width / 2) * ratio,
                       height / 2 + (rect.y - frame.y - frame.height / 2) * ratio,
                       rect.width * ratio, rect.height * ratio)
    }
    readonly property real gap: 2 // de cada lado: duas telas encostadas continuam sendo duas
    readonly property real stroke: {
        let shortest = Infinity
        for (const { width, height } of shown.map(sizeOf).concat(monitors.map(monitor => monitor.area)))
            shortest = Math.min(shortest, width, height)
        return Math.max(3, Math.min(9, shortest * ratio * 0.08))
    }

    Repeater {
        model: root.monitors
        delegate: Rectangle {
            id: monitor
            required property var modelData
            readonly property rect at: root.drawn(modelData.area)
            objectName: "monitor-" + modelData.name
            x: at.x + root.gap
            y: at.y + root.gap
            width: at.width - 2 * root.gap
            height: at.height - 2 * root.gap
            radius: root.stroke * 2
            color: "transparent"
            border.width: root.stroke
            border.color: Theme.dark ? "#FFFFFF" : Theme.navy

            Text {
                anchors.fill: parent
                anchors.margins: 2 * root.stroke
                text: root.severalMonitors ? monitor.modelData.label : qsTr("Este computador")
                textFormat: Text.PlainText
                color: Theme.text
                font.pixelSize: Theme.body
                // Em um monitor estreito, a letra diminui para nenhuma palavra se partir ao meio.
                fontSizeMode: Text.Fit
                minimumPixelSize: 9
                horizontalAlignment: Text.AlignHCenter
                verticalAlignment: Text.AlignVCenter
                wrapMode: Text.WordWrap
                elide: Text.ElideRight
            }
        }
    }

    // Quem está mudando de lugar, pela chave: ninguém mostra contato com o lugar que ela deixou.
    readonly property var moving: {
        const found = []
        for (let i = 0; i < drawings.count; ++i)
            if (drawings.itemAt(i)?.moving)
                found.push(drawings.itemAt(i).key)
        return found
    }

    // Pela quantidade, e não pela lista: um estado novo a cada segundo recriaria tudo, inclusive a tela
    // que a pessoa está arrastando.
    Repeater {
        id: drawings
        model: root.shown.length
        delegate: DeskTablet {
            required property int index
            anchors.fill: parent
            desk: root
            info: root.shown[index] ?? root.ghost
        }
    }
}
