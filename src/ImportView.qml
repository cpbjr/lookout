// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Import Sessions, under Settings (HQ's spec 3x-morepages §14): Claude Code and Codex conversations on the gateway's
// computer. Pick one to read it first, then Import, which opens it as a chat.
Item {
    id: page
    objectName: "importView"
    readonly property var imp: backend.importer
    readonly property var preview: imp.preview
    readonly property bool previewing: preview.id !== undefined

    ScrollView {
        id: scroller
        anchors.fill: parent
        contentWidth: availableWidth
        ColumnLayout {
            width: scroller.availableWidth
            spacing: 6

            RowLayout {
                Layout.fillWidth: true
                Layout.leftMargin: 8
                Layout.rightMargin: 16
                Layout.topMargin: 8
                Button {
                    objectName: "importBack"
                    flat: true
                    font.capitalization: Font.MixedCase
                    text: "‹  " + (page.previewing ? qsTr("Import Sessions") : qsTr("Settings"))
                    onClicked: page.previewing ? page.imp.closePreview() : backend.settings.back()
                }
                Item { Layout.fillWidth: true }
                AccentButton {
                    objectName: "importButton"
                    visible: page.previewing && page.preview.status === "ok"
                    text: page.imp.importing ? qsTr("Importing…")
                        : (page.preview.already || "").length > 0 ? qsTr("Open in Hermes") : qsTr("Import")
                    enabled: !page.imp.importing
                    onClicked: page.imp.importOpen()
                }
            }

            // The list.
            ColumnLayout {
                visible: !page.previewing
                Layout.fillWidth: true
                Layout.leftMargin: 16
                Layout.rightMargin: 16
                spacing: 6
                Label {
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    text: qsTr("Bring a conversation into Hermes and pick up where you left off.")
                }
                Label {
                    objectName: "importHost"
                    visible: page.imp.host.length > 0
                    color: theme.colors.muted
                    text: qsTr("Reading from %1").arg(page.imp.host)
                }
                RowLayout {
                    Layout.fillWidth: true
                    Repeater {
                        model: [{key: "", name: qsTr("All")}, {key: "claude", name: "Claude Code"}, {key: "codex", name: "Codex"}]
                        delegate: Button {
                            required property var modelData
                            objectName: "importSource-" + (modelData.key || "all")
                            checkable: true
                            checked: page.imp.source === modelData.key
                            font.capitalization: Font.MixedCase
                            text: modelData.name
                            onClicked: page.imp.setSource(modelData.key)
                        }
                    }
                    Item { Layout.fillWidth: true }
                    Label { visible: backend.bots.count > 1; text: qsTr("Import Into"); color: theme.colors.muted }
                    ComboBox {
                        objectName: "importBot"
                        visible: backend.bots.count > 1
                        model: backend.bots
                        textRole: "name"
                        valueRole: "profile"
                        Component.onCompleted: currentIndex = Math.max(0, indexOfValue(page.imp.profile))
                        onActivated: page.imp.load(currentValue)
                    }
                }
                TextField {
                    objectName: "importSearch"
                    Layout.fillWidth: true
                    placeholderText: qsTr("Search Loaded Sessions")
                    onTextChanged: page.imp.setQuery(text)
                }

                Label {
                    visible: page.imp.loading && page.imp.total === 0
                    color: theme.colors.muted
                    text: qsTr("Finding Conversations…")
                }
                ColumnLayout {
                    objectName: "importError"
                    visible: page.imp.error.length > 0 && page.imp.total === 0
                    Layout.fillWidth: true
                    Label { text: qsTr("Couldn’t Find Sessions"); font.bold: true }
                    Label {
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        color: theme.colors.muted
                        text: page.imp.unsupported ? qsTr("This gateway’s Hermes is too old to import conversations. Updating Hermes adds it.")
                                                   : qsTr("Check your connection to your gateway, then try again. An older Hermes may need an update.")
                    }
                    Button { font.capitalization: Font.MixedCase; text: qsTr("Try Again"); onClicked: page.imp.load() }
                }
                ColumnLayout {
                    objectName: "importEmpty"
                    visible: page.imp.loaded && !page.imp.loading && page.imp.error.length === 0 && page.imp.total === 0
                    Layout.fillWidth: true
                    Label { text: qsTr("No Conversations Found"); font.bold: true }
                    Label {
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        color: theme.colors.muted
                        text: qsTr("Claude Code and Codex sessions on your gateway computer will appear here.")
                    }
                }
                ColumnLayout {
                    objectName: "importNoMatch"
                    visible: page.imp.total > 0 && page.imp.rows.length === 0
                    Layout.fillWidth: true
                    Label { text: qsTr("No Matching Conversations"); font.bold: true }
                    Label { color: theme.colors.muted; text: qsTr("Try another title or folder, or load more sessions.") }
                }
            }
            Repeater {
                model: page.imp.rows
                delegate: ItemDelegate {
                    required property var modelData
                    required property int index
                    objectName: "importRow-" + index
                    visible: !page.previewing
                    Layout.fillWidth: true
                    leftPadding: 16
                    rightPadding: 16
                    topPadding: 8
                    bottomPadding: 8
                    onClicked: page.imp.openPreview(modelData.id)
                    contentItem: ColumnLayout {
                        spacing: 2
                        Label { text: modelData.title; font.bold: true; Layout.fillWidth: true; elide: Text.ElideRight }
                        Label { text: modelData.line; color: theme.colors.muted; Layout.fillWidth: true; elide: Text.ElideRight }
                        Label {
                            visible: modelData.excerpt.length > 0
                            text: modelData.excerpt
                            Layout.fillWidth: true
                            wrapMode: Text.Wrap
                            maximumLineCount: 2
                            elide: Text.ElideRight
                        }
                    }
                }
            }
            Button {
                objectName: "importMore"
                visible: !page.previewing && page.imp.more
                Layout.leftMargin: 8
                flat: true
                font.capitalization: Font.MixedCase
                text: page.imp.loading ? qsTr("Loading…") : qsTr("Load More Sessions")
                enabled: !page.imp.loading
                onClicked: page.imp.loadMore()
            }
            Label {
                objectName: "importUnreadable"
                visible: !page.previewing && page.imp.unreadable > 0
                Layout.leftMargin: 16
                Layout.rightMargin: 16
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: theme.colors.muted
                font.pixelSize: 12
                text: qsTr("Some logs were empty, unreadable, or too large to preview.")
            }

            // One conversation, before it's imported.
            ColumnLayout {
                objectName: "importPreview"
                visible: page.previewing
                Layout.fillWidth: true
                Layout.leftMargin: 16
                Layout.rightMargin: 16
                spacing: 8
                Label { text: page.preview.title || ""; font.bold: true; font.pixelSize: 18; Layout.fillWidth: true; wrapMode: Text.Wrap }
                Label {
                    visible: page.preview.status === "loading"
                    color: theme.colors.muted
                    text: qsTr("Loading…")
                }
                Label {
                    visible: page.preview.status === "failed"
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    color: theme.colors.red
                    text: qsTr("Couldn’t load this conversation.") + " " + (page.preview.reason || "")
                }
                Label {
                    objectName: "importAlready"
                    visible: (page.preview.already || "").length > 0
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    text: qsTr("This conversation is already in Hermes. Open your existing copy to continue.")
                }
                Repeater {
                    model: page.preview.messages || []
                    delegate: Rectangle {
                        required property var modelData
                        Layout.alignment: modelData.mine ? Qt.AlignRight : Qt.AlignLeft
                        Layout.maximumWidth: scroller.availableWidth * 0.75
                        implicitWidth: Math.min(bubble.implicitWidth + 20, scroller.availableWidth * 0.75)
                        implicitHeight: bubble.implicitHeight + 16
                        radius: theme.radius
                        color: modelData.mine ? theme.colors.selection : "transparent"
                        border.color: theme.colors.selection
                        Label {
                            id: bubble
                            anchors.fill: parent
                            anchors.margins: 8
                            wrapMode: Text.Wrap
                            textFormat: Text.PlainText
                            text: modelData.text
                        }
                    }
                }
                Label {
                    objectName: "importTruncated"
                    visible: page.preview.truncated === true
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    color: theme.colors.muted
                    text: qsTr("Preview shortened for readability. The complete conversation is imported.")
                }
                Label {
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    color: theme.colors.muted
                    font.pixelSize: 12
                    text: qsTr("Copies conversation text. Source files stay unchanged. Tool output and reasoning are not carried over.")
                }
            }
            Item { Layout.preferredHeight: 16 }
        }
    }
}
