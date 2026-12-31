// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// GBrain (HQ 2's GBrain page): the bot's knowledge base, through HQ's GBrain add-on. Pages lists recent pages, or
// what a search found; Facts lists what you saved. A page reads whole, with its links, backlinks and history, and
// each opens in place. Opening GBrain leaves the chat and its draft as they were.
Item {
    id: page
    objectName: "gbrainView"
    readonly property var brain: backend.gbrain
    readonly property bool reading: brain.page.slug !== undefined
    signal addFact()

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 16
        spacing: 10

        RowLayout {
            Layout.fillWidth: true
            Button {
                objectName: "gbrainBack"
                visible: page.reading
                flat: true
                text: "‹ " + qsTr("Back")
                onClicked: page.brain.back()
            }
            Label {
                Layout.fillWidth: true
                text: page.reading ? (page.brain.page.title || page.brain.page.slug) : qsTr("GBrain")
                font.pixelSize: 20
                font.bold: true
                elide: Text.ElideRight
            }
            Label {
                visible: !page.reading && page.brain.status.count !== undefined
                color: theme.colors.muted
                text: qsTr("%n pages", "", page.brain.status.count || 0)
            }
            BusyIndicator {
                running: page.brain.loading || page.brain.page.loading === true
                visible: running
                implicitWidth: 22
                implicitHeight: 22
            }
            CheckBox {
                objectName: "gbrainRecall"
                visible: !page.reading && page.brain.status.enabled === true
                text: qsTr("Recall by Itself")
                checked: page.brain.status.autoRecall === true
                onToggled: page.brain.setAutoRecall(checked)
                ToolTip.visible: hovered
                ToolTip.text: qsTr("The bot looks things up in GBrain as it answers. Off unless you turn it on.")
            }
            Button {
                objectName: "gbrainRefresh"
                flat: true
                text: qsTr("Refresh")
                enabled: !page.brain.loading
                onClicked: page.brain.refresh()
            }
        }

        // Not set up, or something went wrong: in words.
        Label {
            objectName: "gbrainError"
            Layout.fillWidth: true
            visible: page.brain.error.length > 0
            wrapMode: Text.Wrap
            color: page.brain.status.ready === true ? theme.colors.red : theme.colors.muted
            text: page.brain.error
        }
        Label {
            objectName: "gbrainNotice"
            Layout.fillWidth: true
            visible: page.brain.warning.length > 0 || page.brain.notice.length > 0
            wrapMode: Text.Wrap
            color: theme.colors.muted
            text: [page.brain.notice, page.brain.warning].filter(t => t.length > 0).join(" · ")
        }

        RowLayout {
            Layout.fillWidth: true
            visible: !page.reading && page.brain.status.ready === true
            TabBar {
                objectName: "gbrainScope"
                currentIndex: page.brain.scope === "facts" ? 1 : 0
                TabButton {
                    text: qsTr("Pages")
                    width: implicitWidth
                    font.capitalization: Font.MixedCase
                    onClicked: page.brain.setScope("pages")
                }
                TabButton {
                    text: qsTr("Facts")
                    width: implicitWidth
                    font.capitalization: Font.MixedCase
                    onClicked: page.brain.setScope("facts")
                }
            }
            Button {
                objectName: "gbrainAddFact"
                visible: page.brain.scope === "facts" && page.brain.status.canSave === true
                text: qsTr("Add Fact…")
                onClicked: page.addFact()
            }
            TextField {
                id: search
                objectName: "gbrainSearch"
                Layout.fillWidth: true
                placeholderText: qsTr("Search GBrain")
                selectByMouse: true
                onAccepted: page.brain.setSearch(text)
                onTextEdited: if (text.length === 0) page.brain.setSearch("")
            }
        }

        // The list: pages or facts.
        ListView {
            id: list
            objectName: "gbrainList"
            Layout.fillWidth: true
            Layout.fillHeight: true
            visible: !page.reading && page.brain.status.ready === true
            clip: true
            spacing: 4
            model: page.brain.scope === "facts" ? page.brain.facts : page.brain.results
            ScrollBar.vertical: ScrollBar {}
            delegate: ItemDelegate {
                id: row
                required property int index
                required property var modelData
                objectName: "gbrainItem-" + index
                width: ListView.view.width
                onClicked: if (modelData.slug) page.brain.openPage(modelData.slug, modelData.sourceId || "")
                TapHandler {
                    acceptedButtons: Qt.RightButton
                    enabled: !!row.modelData.id && page.brain.status.canCorrect === true
                    onTapped: correct.ask(row.modelData)
                }
                contentItem: ColumnLayout {
                    spacing: 2
                    Label {
                        Layout.fillWidth: true
                        text: row.modelData.title || row.modelData.text
                        font.bold: true
                        elide: Text.ElideRight
                    }
                    Label {
                        Layout.fillWidth: true
                        visible: !!row.modelData.title && row.modelData.text.length > 0
                        text: row.modelData.text
                        wrapMode: Text.Wrap
                        maximumLineCount: 3
                        elide: Text.ElideRight
                        color: theme.colors.muted
                    }
                    Label {
                        Layout.fillWidth: true
                        font.pixelSize: 11
                        color: theme.colors.muted
                        text: [row.modelData.type, row.modelData.visibility === "private" ? qsTr("Private") : row.modelData.visibility === "world" ? qsTr("Shared") : "",
                               (row.modelData.date || "").slice(0, 10)].filter(t => t && t.length > 0).join(" · ")
                    }
                }
            }
        }
        Label {
            objectName: "gbrainEmpty"
            Layout.fillWidth: true
            visible: !page.reading && page.brain.status.ready === true && !page.brain.loading && list.count === 0
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
            color: theme.colors.muted
            text: page.brain.search.length > 0 ? qsTr("Nothing in GBrain matches “%1”.").arg(page.brain.search)
                : page.brain.scope === "facts" ? qsTr("No facts yet. Save a message to GBrain to find it here.")
                : qsTr("No pages yet. Add a page on the GBrain host, or open Facts to see saved messages.")
        }

        // A page, whole: its words, then its facts, links, backlinks and history.
        ScrollView {
            objectName: "gbrainPage"
            Layout.fillWidth: true
            Layout.fillHeight: true
            visible: page.reading
            clip: true
            ColumnLayout {
                width: parent.width
                spacing: 8
                TextEdit {
                    objectName: "gbrainPageBody"
                    Layout.fillWidth: true
                    readOnly: true
                    selectByMouse: true
                    wrapMode: TextEdit.Wrap
                    textFormat: TextEdit.MarkdownText
                    color: theme.foreground
                    selectionColor: theme.colors.selection
                    text: page.brain.page.body || ""
                }
                Repeater {
                    model: [{ key: "facts", title: qsTr("Facts") }, { key: "links", title: qsTr("Links") },
                            { key: "backlinks", title: qsTr("Linked From") }, { key: "timeline", title: qsTr("History") }]
                    delegate: ColumnLayout {
                        id: part
                        required property var modelData
                        readonly property var items: page.brain.page[modelData.key] || []
                        Layout.fillWidth: true
                        visible: items.length > 0
                        spacing: 2
                        Label {
                            text: part.modelData.title
                            font.bold: true
                            color: theme.colors.muted
                        }
                        Repeater {
                            model: part.items
                            delegate: ItemDelegate {
                                required property var modelData
                                required property int index
                                objectName: "gbrainPage-" + part.modelData.key + "-" + index
                                Layout.fillWidth: true
                                enabled: !!modelData.slug
                                onClicked: page.brain.openPage(modelData.slug, modelData.sourceId || "")
                                contentItem: Label {
                                    text: modelData.date && part.modelData.key === "timeline" ? modelData.date + "  " + modelData.text
                                        : (modelData.title || modelData.text)
                                    wrapMode: Text.Wrap
                                    color: modelData.slug ? theme.accent : theme.foreground
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    // Correct Fact: new words for a fact you saved, kept for the same readers.
    Dialog {
        id: correct
        objectName: "gbrainCorrect"
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        width: Math.min(page.width - 40, 520)
        title: qsTr("Correct Fact")
        property var original: ({})
        function ask(fact) {
            original = fact
            words.text = fact.text
            open()
        }
        standardButtons: Dialog.Save | Dialog.Cancel
        onAccepted: page.brain.correctFact(original, words.text)
        TextArea {
            id: words
            objectName: "gbrainCorrectWords"
            anchors.fill: parent
            wrapMode: TextEdit.Wrap
        }
    }
}
