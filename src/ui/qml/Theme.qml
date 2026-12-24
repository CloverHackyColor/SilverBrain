pragma Singleton
import QtQuick 2.15
import QtQuick.Controls 2.15
import SilverBrain 1.0

QtObject {
    id: root
    property bool dark: false

    readonly property color windowColor:          dark ? "#2a2a2e" : "#f2f1ee"
    readonly property color windowTextColor:      dark ? "#e8e6e1" : "#26251f"
    readonly property color baseColor:            dark ? "#1f1f23" : "#ffffff"
    readonly property color textColor:            dark ? "#e8e6e1" : "#26251f"
    readonly property color alternateBaseColor:   dark ? "#35353a" : "#e7e4de"
    readonly property color buttonColor:          dark ? "#3a3a40" : "#ffffff"
    readonly property color buttonTextColor:      dark ? "#e8e6e1" : "#26251f"
    readonly property color highlightColor:       dark ? "#0a84ff" : "#007aff"
    readonly property color highlightedTextColor: "#ffffff"
    readonly property color linkColor:            dark ? "#66aaff" : "#0066cc"
    readonly property color placeholderTextColor: dark ? "#808086" : "#a09a8e"
    readonly property color disabledTextColor:    dark ? "#808086" : "#a09a8e"
    readonly property color borderColor:          dark ? "#4a4a52" : "#d4d1c9"
}