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
    readonly property color accentColor:        dark ? "#5b8ff0" : "#2f6feb"

    readonly property color accentHoverColor:   dark ? "#7aa3f5" : "#3b7bf1"
    readonly property color accentPressedColor: dark ? "#4a7be0" : "#2564d0"
    readonly property color accentTextOn:       "#ffffff"          // текст на акцентной кнопке

    readonly property color dangerColor:        dark ? "#ef5350" : "#c62828"
    readonly property color dangerHoverColor:   dark ? "#f6685f" : "#d94343"
    readonly property color dangerTextOn:       "#ffffff"

    readonly property color successColor:       dark ? "#4caf50" : "#2e7d32"
    readonly property color warningColor:       dark ? "#f5a742" : "#e67e22"
    readonly property color separatorColor:     dark ? "#3a3a3c" : "#d9d6cf"

    readonly property color disabledButtonColor: dark ? "#3a3a3c" : "#e4e2dc"

}