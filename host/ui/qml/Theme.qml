// Cores e medidas da marca MultiDisplay, tiradas do logotipo, para fundo claro e escuro.
pragma Singleton
import QtQuick

QtObject {
    // Segue o sistema. Alterável só para os ensaios conferirem as duas paletas.
    property bool dark: Application.styleHints.colorScheme === Qt.Dark

    readonly property color navy: "#071938"
    readonly property color gradientStart: dark ? "#0085FF" : "#075BFF"
    readonly property color gradientEnd: dark ? "#00E6FB" : "#00C7EA"

    readonly property color window: dark ? navy : "#FFFFFF"
    readonly property color surface: dark ? "#0D2347" : "#F1F6FC"
    readonly property color line: dark ? "#2A4675" : "#CBD7E6"
    readonly property color text: dark ? "#F4F8FF" : navy
    readonly property color muted: dark ? "#AFC0DB" : "#4A5C78"
    readonly property color accent: dark ? "#5CC0FF" : "#0A56E8"
    // Texto sobre a cor de destaque.
    readonly property color accentInk: dark ? navy : "#FFFFFF"
    readonly property color danger: dark ? "#FF9A8F" : "#B3261E"
    // O aparelho em evidência, igual na lista e na mesa.
    readonly property color picked: Qt.tint(window, Qt.alpha(accent, 0.12))

    readonly property int gap: 16
    readonly property int margin: 28
    readonly property int body: 14
    readonly property int small: 12
    readonly property int title: 20
    // Montserrat combina com o logotipo; sem ela, vale a fonte do sistema.
    readonly property string heading: Qt.fontFamilies().includes("Montserrat") ? "Montserrat" : Application.font.family
    readonly property int motion: 160
}
