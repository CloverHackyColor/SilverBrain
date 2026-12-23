pragma Singleton
import QtQuick
import QtQuick.Controls

QtObject {
    id: root
    property bool dark: false
    readonly property Palette palette: dark ? darkPalette : lightPalette

    readonly property Palette lightPalette: Palette {
        window: "#f2f1ee"
        windowText: "#26251f"
        base: "#ffffff"
        text: "#26251f"
        alternateBase: "#e7e4de"
        button: "#ffffff"
        buttonText: "#26251f"
        placeholderText: "#a09a8e"
        highlight: "#007aff"
        highlightedText: "#ffffff"
        toolTipBase: "#55524a"
        toolTipText: "#ffffff"
        link: "#0066cc"
        disabled: Palette { windowText: "#a09a8e" }
    }

    readonly property Palette darkPalette: Palette {
        window: "#2a2a2e"
        windowText: "#e8e6e1"
        base: "#1f1f23"
        text: "#e8e6e1"
        alternateBase: "#35353a"
        button: "#3a3a40"
        buttonText: "#e8e6e1"
        placeholderText: "#808086"
        highlight: "#0a84ff"
        highlightedText: "#ffffff"
        toolTipBase: "#55555c"
        toolTipText: "#e8e6e1"
        link: "#66aaff"
        disabled: Palette { windowText: "#808086" }
    }
}
