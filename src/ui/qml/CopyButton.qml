import QtQuick 2.15
import SilverBrain 1.0

Item {
    id: root
    width: 20; height: 20
    property string text: ""          // что копировать

    property bool copied: false

    Canvas {
        id: icon
        anchors.fill: parent
        antialiasing: true

        property color stroke: root.copied ? "#2e7d32"
                              : copyArea.containsMouse ? "#26251f" : "#a8a8a2"
        onStrokeChanged: requestPaint()
        onPaint: {
            const ctx = getContext("2d")
            ctx.clearRect(0, 0, width, height)
            ctx.strokeStyle = stroke
            ctx.lineWidth = 1.8
            ctx.lineJoin = "round"
            ctx.lineCap = "round"
            if (root.copied) {
                // галочка «Copied»
                ctx.beginPath()
                ctx.moveTo(4, 11)
                ctx.lineTo(8, 15)
                ctx.lineTo(16, 5)
                ctx.stroke()
            } else {
                // две наложенные «страницы» — классический copy
                ctx.beginPath()                       // задний листок
                ctx.moveTo(8, 6)
                ctx.lineTo(8, 3)
                ctx.lineTo(16, 3)
                ctx.lineTo(16, 12)
                ctx.lineTo(14, 12)
                ctx.stroke()
                ctx.strokeRect(4, 6, 10, 10)          // передний листок
            }
        }
    }

    MouseArea {
        id: copyArea
        anchors.fill: parent
        hoverEnabled: true
        cursorShape: Qt.PointingHandCursor
        onClicked: {
            chatModel.copyToClipboard(root.text)
            root.copied = true
            copiedTimer.restart()
        }
    }

    Timer {
        id: copiedTimer
        interval: 1500
        onTriggered: root.copied = false
    }
}
