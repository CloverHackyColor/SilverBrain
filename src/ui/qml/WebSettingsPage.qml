import QtQuick 2.15
import QtQuick.Controls 2.15
import QtQuick.Layouts 1.15
import SilverBrain 1.0

Page {
    id: page
    title: qsTr("Web search settings")

    SearchSettings { id: ss }

    property int editIndex: -1
    property var draft: null

    function startAdd() {
        editIndex = -1
        draft = { name:"", url:"", method:"GET", body:"", headers:"",
                  key:"", folderId:"", format:"json", resultsPath:"results",
                  title:"title", urlField:"url", snippet:"content",
                  htmlBlockRe:"", base64:false }
    }

    function startEdit(i) {
        editIndex = i
        const e = ss.engines[i]
        draft = { name: e.name, url: e.url, method: e.method, body: e.body,
                  headers: e.headers ? e.headers.join("\n") : "",
                  key: e.key, folderId: e.folderId, format: e.format,
                  resultsPath: e.resultsPath, title: e.title,
                  urlField: e.urlField, snippet: e.snippet,
                  htmlBlockRe: e.htmlBlockRe, base64: e.base64 === true }
    }

    function collectDraft() {
        const m = {}
        for (const k in draft) m[k] = draft[k]
        m.headers = String(draft.headers || "").split("\n")
                      .map(s => s.trim()).filter(s => s.length > 0)
        return m
    }

    component Field : TextField {
        property string label: ""    
        Layout.fillWidth: true
        text: page.draft ? (page.draft[label] || "") : ""
        onTextChanged: if (page.draft && text !== (page.draft[label] || ""))
            page.draft[label] = text
        selectByMouse: true
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 16
        spacing: 10

        RowLayout {
            Layout.fillWidth: true
            Button {
                text: qsTr("← Back")
                flat: true
                onClicked: showWebSettings = false
            }
            Label {
                text: qsTr("Web search settings")
                font.bold: true
                font.pixelSize: 18
                Layout.fillWidth: true
            }
        }


        // ---- Список движков ----
        Label { text: qsTr("Engines"); font.bold: true }

        ListView {
            id: engineList
            Layout.fillWidth: true
            Layout.preferredHeight: contentHeight
            model: ss.engines
            spacing: 4

            delegate: RowLayout {
                width: engineList.width
                RadioButton {
                    checked: modelData.active
                    onToggled: if (checked) ss.setActive(index)
                }
                Label {
                    text: modelData.name + "   (" + modelData.method + ", " +
                          modelData.format + (modelData.key ? ", 🔑)" : ")")
                    Layout.fillWidth: true
                    elide: Text.ElideRight
                }
                Button {
                    text: qsTr("Edit")
                    flat: true
                    onClicked: page.startEdit(index)
                }
                Button {
                    text: "✕"
                    flat: true
                    onClicked: ss.removeAt(index)
                }
            }
        }

        ToolSeparator { Layout.fillWidth: true }

        // ---- Форма ----
        Label {
            text: editIndex < 0
                  ? qsTr("New engine")
                  : qsTr("Edit: %1").arg(draft ? draft.name || "" : "")
            font.bold: true
        }

        Flickable {
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            contentHeight: formCol.height

            ColumnLayout {
                id: formCol
                width: page.width - 32
                spacing: 6
                visible: page.draft !== null

                GridLayout {
                    columns: 2
                    columnSpacing: 12
                    rowSpacing: 6
                    Layout.fillWidth: true

                    Label { text: qsTr("Name") }
                    Field { label: "name" }

                    Label { text: qsTr("URL template") }
                    Field { label: "url" }

                    Label { text: qsTr("Method") }
                    ComboBox {
                        Layout.fillWidth: true
                        model: ["GET", "POST"]
                        currentIndex: page.draft
                            ? Math.max(0, model.indexOf(page.draft.method)) : 0
                        onActivated: if (page.draft) page.draft.method = model[currentIndex]
                    }

                    Label { text: qsTr("API key") }
                    Field {
                        label: "key"
                        echoMode: TextInput.Password
                    }

                    Label { text: qsTr("Folder ID (Yandex)") }
                    Field { label: "folderId" }

                    Label { text: qsTr("Response format") }
                    ComboBox {
                        Layout.fillWidth: true
                        model: ["json", "xml", "html"]
                        currentIndex: page.draft
                            ? Math.max(0, model.indexOf(page.draft.format)) : 0
                        onActivated: if (page.draft) page.draft.format = model[currentIndex]
                    }
                }

                Label {
                    visible: page.draft && page.draft.method === "POST"
                    text: qsTr("POST body template")
                    color: "gray"
                }
                TextArea {
                    visible: page.draft && page.draft.method === "POST"
                    Layout.fillWidth: true
                    Layout.preferredHeight: 60
                    wrapMode: TextEdit.WrapAnywhere
                    text: page.draft ? (page.draft.body || "") : ""
                    onTextChanged: if (page.draft) page.draft.body = text
                }

                Label { text: qsTr("Extra headers (one per line)"); color: "gray" }
                TextArea {
                    Layout.fillWidth: true
                    Layout.preferredHeight: 60
                    wrapMode: TextEdit.WrapAnywhere
                    text: page.draft ? (page.draft.headers || "") : ""
                    onTextChanged: if (page.draft) page.draft.headers = text
                }

                // Поля JSON — видны только для формата json
                GridLayout {
                    columns: 2
                    columnSpacing: 12
                    rowSpacing: 6
                    Layout.fillWidth: true
                    visible: page.draft && page.draft.format === "json"

                    Label { text: qsTr("Results path") }
                    Field { label: "resultsPath" }
                    Label { text: qsTr("Title field") }
                    Field { label: "title" }
                    Label { text: qsTr("URL field") }
                    Field { label: "urlField" }
                    Label { text: qsTr("Snippet field") }
                    Field { label: "snippet" }
                }

                Label {
                    visible: page.draft && page.draft.format === "html"
                    text: qsTr("HTML regex (named groups: url, title, snippet)")
                    color: "gray"
                }
                TextArea {
                    visible: page.draft && page.draft.format === "html"
                    Layout.fillWidth: true
                    Layout.preferredHeight: 60
                    wrapMode: TextEdit.WrapAnywhere
                    text: page.draft ? (page.draft.htmlBlockRe || "") : ""
                    onTextChanged: if (page.draft) page.draft.htmlBlockRe = text
                }

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8

                    TextField {
                        id: testQuery
                        Layout.fillWidth: true
                        placeholderText: qsTr("Test query, e.g. Neptune diameter")
                    }
                    Button {
                        text: qsTr("Test")
                        enabled: page.draft && page.draft.url
                        onClicked: ss.testDraft(page.collectDraft(), testQuery.text || "Neptune diameter")
                    }
                }
                ScrollView {
                    Layout.fillWidth: true
                    Layout.preferredHeight: 100
                    TextArea {
                        readOnly: true
                        wrapMode: TextEdit.WrapAnywhere
                        text: testOutput
                        color: text.startsWith("Error") || text.startsWith("No results")
                               ? "tomato" : "green"
                    }
                    property string testOutput: ""
                }

                RowLayout {
                    spacing: 8
                    Button {
                        text: editIndex < 0 ? qsTr("Add engine") : qsTr("Save changes")
                        enabled: page.draft && page.draft.name && page.draft.url
                        onClicked: {
                            if (editIndex < 0) ss.addEngine(page.collectDraft())
                            else ss.updateEngine(editIndex, page.collectDraft())
                            page.draft = null
                            page.editIndex = -1
                        }
                    }
                    Button {
                        text: qsTr("Cancel")
                        flat: true
                        onClicked: { page.draft = null; page.editIndex = -1 }
                    }
                }
            }
        }

        ToolSeparator { Layout.fillWidth: true }

        // ---- Пресеты ----
        Label { text: qsTr("Add from preset"); font.bold: true }
        Flow {
            Layout.fillWidth: true
            spacing: 8
            Repeater {
                model: ["SearXNG", "DuckDuckGo Lite", "Brave Search",
                        "Tavily", "Wikipedia (ru)", "Yandex Search API v2"]
                Button {
                    text: modelData
                    onClicked: {
                        page.draft = ss.presetDraft(modelData)
                        page.editIndex = -1
                    }
                }
            }
        }
    }
}
