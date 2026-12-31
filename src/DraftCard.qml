// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// A message the bot drafted for you to send to someone else (HQ's draft card): where it goes, its words, and Send,
// Edit and Don't Send. Nothing is sent from here: Send tells the bot to send exactly these words with its own tool.
Rectangle {
    id: draft
    required property var card
    required property string name
    readonly property bool waiting: card.waiting === true
    property bool editing: false
    property bool threadOpen: false
    objectName: name
    Layout.fillWidth: true
    implicitHeight: column.implicitHeight + 24
    radius: theme.radius
    color: theme.colors.selection
    border.color: waiting ? theme.accent : "transparent"

    ColumnLayout {
        id: column
        anchors.fill: parent
        anchors.margins: 12
        spacing: 6
        Label {
            Layout.fillWidth: true
            font.bold: true
            text: draft.card.heading || ""
        }
        Repeater {
            model: draft.card.fields || []
            delegate: RowLayout {
                required property var modelData
                Layout.fillWidth: true
                spacing: 8
                Label {
                    Layout.preferredWidth: 60
                    color: theme.colors.muted
                    text: modelData.label
                }
                Label {
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    font.bold: modelData.strong
                    text: modelData.value
                }
            }
        }
        // The conversation it answers, when the bot gave one.
        Button {
            objectName: draft.name + "-thread"
            visible: (draft.card.thread || []).length > 0
            flat: true
            text: draft.threadOpen ? qsTr("Hide Conversation") : (draft.card.threadTitle || "")
            onClicked: draft.threadOpen = !draft.threadOpen
        }
        Repeater {
            model: draft.threadOpen ? (draft.card.thread || []) : []
            delegate: Label {
                required property var modelData
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: theme.colors.muted
                text: [modelData.from, modelData.when].filter(s => s.length > 0).join(" · ")
                      + (modelData.from.length + modelData.when.length > 0 ? "\n" : "") + modelData.text
            }
        }
        Rectangle {
            Layout.fillWidth: true
            implicitHeight: 1
            color: theme.colors.muted
            opacity: 0.4
        }
        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            Rectangle {
                Layout.fillHeight: true
                implicitWidth: 3
                radius: 1.5
                color: theme.accent
            }
            TextArea {
                id: words
                objectName: draft.name + "-body"
                Layout.fillWidth: true
                readOnly: !draft.editing
                wrapMode: TextEdit.Wrap
                selectByMouse: true
                text: draft.card.body || ""
                background: Item {}
                color: theme.foreground
            }
        }
        RowLayout {
            visible: draft.waiting
            Layout.fillWidth: true
            Layout.topMargin: 4
            spacing: 8
            Button {
                objectName: draft.name + "-skip"
                flat: true
                text: qsTr("Don’t Send")
                onClicked: backend.answerDraft(draft.card.callId, "", false)
            }
            Item { Layout.fillWidth: true }
            Button {
                objectName: draft.name + "-edit"
                text: draft.editing ? qsTr("Undo Edits") : qsTr("Edit")
                onClicked: {
                    if (draft.editing)
                        words.text = draft.card.body
                    draft.editing = !draft.editing
                    if (draft.editing)
                        words.forceActiveFocus()
                }
            }
            AccentButton {
                objectName: draft.name + "-send"
                enabled: words.text.trim().length > 0
                text: qsTr("Send")
                onClicked: backend.answerDraft(draft.card.callId, words.text, true)
            }
        }
        Label {
            objectName: draft.name + "-status"
            visible: !draft.waiting
            Layout.fillWidth: true
            color: draft.card.state === "sent" ? theme.colors.green : theme.colors.muted
            text: draft.card.statusText || ""
        }
    }
}
