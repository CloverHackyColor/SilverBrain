
import QtQuick 2.15
import QtQuick.Controls 2.15
import Qt.labs.platform 1.1
import SilverBrain 1.0

// ChatBubble.qml
Item {
    id: root

    property bool isUser
    property string messageText
    property string reasoningText
    property bool reasoningExpanded: true
    property bool streaming: false
    property string imageSource: "" 
    onImageSourceChanged: console.log("### imgSrc ->", imageSource)
    //onMessageTextChanged: if (!root.isUser) console.log("### assistant text:", messageText)


    implicitHeight: bubble.implicitHeight

        // Функция разбиения контента на текстовые и SVG-сегменты
    function splitContent(text) {
        var segments = [];
        // Регулярное выражение для поиска SVG-блоков
        // Поддерживает: ```xml ... ```, ```svg ... ```, и голые <svg>...</svg>
        var svgPattern = /(```(?:xml|svg)\s*([\s\S]*?)```)|(<svg[\s\S]*?<\/svg>)/gi;
        
        var lastIndex = 0;
        var match;
        
        while ((match = svgPattern.exec(text)) !== null) {
            // Текст перед SVG-блоком
            if (match.index > lastIndex) {
                segments.push({
                    type: "text",
                    content: text.substring(lastIndex, match.index)
                });
            }
            
            // Извлекаем чистый SVG-код
            var svgCode = match[2] || match[3] || "";
            svgCode = svgCode.trim();
            
            // Проверяем, что это действительно валидный SVG
            if (svgCode.toLowerCase().indexOf("<svg") !== -1 && svgCode.toLowerCase().indexOf("</svg>") !== -1) {
                segments.push({ type: "svg", content: svgCode });
            } else {
                segments.push({ type: "text", content: match[1] || svgCode });  // не терять блок
            }
            
            lastIndex = match.index + match[0].length;
        }
        
        // Остаток текста после последнего SVG
        if (lastIndex < text.length) {
            segments.push({
                type: "text",
                content: text.substring(lastIndex)
            });
        }
        
        return segments;
    }

    function sanitizeSvg(code) {
        var s = code;

        // y2="68/> → y2="68"/>  (закрываем потерянную кавычку)
        s = s.replace(/="([^"<>]*)\/>/g, '="$1"/>');

        // Если нет ни stroke, ни fill — оборачиваем содержимое в группу
        // с дефолтной обводкой; элементы со своими атрибутами её перекроют
        if (s.indexOf("stroke=") === -1 && s.indexOf("fill=") === -1) {
            s = s.replace(/<svg([^>]*)>/,
                '<svg$1><g stroke="#26251f" stroke-width="2" fill="none">')
                .replace("</svg>", "</g></svg>");
        }
        return s;
    }

    TextMetrics {
        id: msg
        text: root.messageText
        font.family: "Segoe UI, Arial, Consolas, sans-serif"
    }

    Rectangle {
        id: bubble

        anchors.left: root.isUser ? undefined : parent.left
        anchors.right: root.isUser ? parent.right : undefined

        width: !root.isUser && root.reasoningText.length > 0
        ? parent.width * 0.8
        : Math.min(parent.width * 0.8,
                    Math.max(120, msg.width + 24))

        implicitHeight: content.implicitHeight + 20

     //   color: root.isUser ? "#e8efff" : "#f3f3f0"
         // Различаем reasoning и answer визуально
        color: {
            if (!root.isUser && root.reasoningText.length > 0 && !root.messageText)
                return "#f0f4ff"          // пузырь размышлений
            return root.isUser ? "#e3f2fd" : "#ffffff"
        }
        radius: 10

        Column {
            id: content

            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.margins: 12

            spacing: 8

            // Превью изображения, приложенного пользователем
            Image {
                id: thumbImg
                visible: root.isUser && root.imageSource.length > 0
                source: root.imageSource
                asynchronous: true
                fillMode: Image.PreserveAspectFit

                height: 96
                
                // paintedWidth — реальная ширина отрисованной области после загрузки
                width: thumbImg.paintedWidth > 0 ? thumbImg.implicitWidth : 128

                onStatusChanged: if (status === Image.Ready || status === Image.Error)
                    console.log("### THUMB:", status === Image.Ready ? "ready" : "error",
                                "w:", width)

                Rectangle {
                    anchors.fill: parent
                    color: "transparent"
                    border.color: "#d0d7de"
                    border.width: 1
                    radius: 4
                }

                MouseArea {
                    anchors.fill: parent
                    cursorShape: Qt.PointingHandCursor
                    onClicked: Qt.openUrlExternally(root.imageSource)
                }
            }

            // Сворачиваемый заголовок reasoning
            Item {
                width: content.width
                height: 28
                visible: !root.isUser && root.reasoningText.length > 0

                Row {
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: 6

                    Text {
                        text: root.reasoningExpanded ? "▼" : "▶"
                        color: "#777777"
                    }

                    Text {
                        text: "Thinking..."
                        color: "#777777"
                    }

                }
                CopyButton {
                    z: 1
                    visible: root.reasoningText.length > 0 && !root.streaming
                    text: root.reasoningText
                }

                MouseArea {
                    anchors.fill: parent
                    cursorShape: Qt.PointingHandCursor
                    onClicked: root.reasoningExpanded = !root.reasoningExpanded
                }
            }
            // Содержимое reasoning
            TextEdit {
                visible: !root.isUser && 
                         root.reasoningExpanded &&
                         root.reasoningText.length > 0

                readOnly: true
                selectByMouse: true
                textFormat: Text.MarkdownText
                wrapMode: TextEdit.Wrap

                width: content.width
                height: implicitHeight

                text: root.reasoningText
                color: "#777777"
                font.italic: true
                //onTextChanged: console.log("[CHAT] R len =", text.length)
            }

            // Основной контент: разбитый на текст и SVG
            Column {
                width: content.width
                spacing: 8

                Repeater {
                    model: root.messageText ? splitContent(root.messageText) : []

                    delegate: Column {
                        id: segRoot
                        width: parent.width
                        spacing: 8
                        property var seg: modelData

                        // Текстовый сегмент
                        TextEdit {
                            visible: segRoot.seg.type === "text"
                            readOnly: true
                            selectByMouse: true
                            textFormat: Text.MarkdownText
                            wrapMode: TextEdit.Wrap
                            width: segRoot.width
                            height: visible ? implicitHeight : 0
                            text: visible ? segRoot.seg.content : ""
                            color: root.isUser ? "#1f4fa3" : "#26251f"
                            font.family: "Segoe UI, Arial, Consolas, sans-serif"
                        }

                        // SVG-сегмент
                        Column {
                            visible: segRoot.seg.type === "svg"
                            width: segRoot.width
                            spacing: 4

                            Row {
                                spacing: 6
                                anchors.horizontalCenter: parent.horizontalCenter

                                Text {
                                    text: "🎨 SVG Preview"
                                    color: "#2e7d32"
                                    font.bold: true
                                    font.pixelSize: 12
                                }

                                Button {
                                    text: "📋 Copy SVG"
                                    font.pixelSize: 10
                                    implicitHeight: 24
                                    background: Rectangle {
                                        radius: 4
                                        color: parent.pressed ? "#d4edda" : "#e8f5e9"
                                        border.color: "#2e7d32"
                                        border.width: 1
                                    }
                                    onClicked: chatModel.copyToClipboard(segRoot.seg.content)
                                }

                                Button {
                                    text: "💾 Save SVG"
                                    font.pixelSize: 10
                                    implicitHeight: 24
                                    background: Rectangle {
                                        radius: 4
                                        color: parent.pressed ? "#d4edda" : "#e8f5e9"
                                        border.color: "#2e7d32"
                                        border.width: 1
                                    }
                                    onClicked: saveSvgDialog.open()
                                }
                            }
                            // Рамка фиксированного размера — якорь стабильности
                            Rectangle {
                                id: svgFrame
                                width: parent.width
                                height: Math.min(400, width)      // квадратная рамка, но не выше 400
                                color: "#fafafa"
                                border.color: "#e0e0e0"
                                border.width: 1
                                radius: 8
                                clip: true                        // ничего не вылезает за рамку

                                Image {
                                    id: svgImage
                                    anchors.centerIn: parent
                                    // жёсткий размер: влезает в рамку, но не превышает «заданный» размер SVG
                                    width: Math.min(svgFrame.width - 20, 600)
                                    height: Math.min(svgFrame.height - 20, 600)
                                    source: segRoot.seg.type === "svg"
                                        ? "data:image/svg+xml;utf8," + encodeURIComponent(sanitizeSvg(segRoot.seg.content))
                                        : ""   // текстовым сегментам нечего грузить
                                    //sourceSize.width: Math.min(parent.width - 20, 600)
                                    fillMode: Image.PreserveAspectFit
                                    sourceSize.width: width * 2    // чёткий растр на retina
                                    sourceSize.height: height * 2

                                    Text {
                                        visible: parent.status === Image.Error
                                        anchors.centerIn: parent
                                        text: "⚠ SVG render error"
                                        color: "#c62828"
                                    }
                                }

                                FileDialog {
                                    id: saveSvgDialog
                                    title: "Save SVG file"
                                    fileMode: FileDialog.SaveFile
                                    nameFilters: ["SVG files (*.svg)"]
                                    defaultSuffix: "svg"
                                    folder: Qt.resolvedUrl(StandardPaths.writableLocation(StandardPaths.DocumentsLocation))
                                    onAccepted: {
                                        var path = file.toString();
                                        if (path.startsWith("file://")) {
                                            path = decodeURIComponent(path.substring(7));
                                            if (Qt.platform.os === "windows" && path.length >= 3 && path[0] === "/" && path[2] === ":")
                                                path = path.substring(1);
                                        }
                                        var xhr = new XMLHttpRequest();
                                        xhr.open("PUT", "file://" + path, false);
                                        xhr.send(segRoot.seg.content);
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }
    Row {
        id: actionRow
        spacing: 4
        visible: !root.isUser && root.messageText.length > 0 && !root.streaming
        anchors.top: bubble.bottom
        anchors.topMargin: 2
        anchors.left: bubble.left
                
        CopyButton {
            visible: !root.isUser && root.messageText.length > 0 && !root.streaming

            text: root.messageText
        }

        ToolButton {
            id: rateUp
            text: "+"
            checkable: true
            checked: model.rating === 1
            font.pixelSize: 14
            font.bold: true
            opacity: hovered || checked ? 1.0 : 0.55

            ToolTip.visible: hovered
            ToolTip.text: qsTr("Good answer")

            // опционально: цвет как у Telegram — зелёный, когда отмечено
            background: Rectangle {
                implicitWidth: 24
                implicitHeight: 24
                radius: 12                                  // круглый
                color: rateUp.checked ? Theme.successColor
                    : rateUp.hovered       ? Theme.separatorColor
                    : "transparent"
            }
            contentItem: Text {
                text: rateUp.text
                font: rateUp.font
 //               color: rateUp.checked ? "#34c759" : rateUp.palette.buttonText
                color: rateUp.checked ? "#ffffff"
                    : rateUp.palette.buttonText
                horizontalAlignment: Text.AlignHCenter
                verticalAlignment: Text.AlignVCenter
            }
            onClicked: chatModel.setRating(model.index, 1)
        }
        ToolButton {
            id: rateDown
            text: "\u2212"
            checkable: true
            checked: model.rating === -1
            font.pixelSize: 16
            font.bold: true
            opacity: hovered || checked ? 1.0 : 0.55

            ToolTip.visible: hovered
            ToolTip.text: qsTr("Bad answer")

            background: Rectangle {
                implicitWidth: 24
                implicitHeight: 24
                radius: 12
                color: rateDown.checked ? Theme.dangerColor
                    : rateDown.hovered ? Theme.separatorColor
                    : "transparent"
            }

            contentItem: Text {
                text: rateDown.text
                font: rateDown.font
                color: rateDown.checked ? "#ffffff"
                    : rateDown.palette.buttonText
                horizontalAlignment: Text.AlignHCenter
                verticalAlignment: Text.AlignVCenter
            }
            onClicked: chatModel.setRating(model.index, -1)
        }
    }
}
