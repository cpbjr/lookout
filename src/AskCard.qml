// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// The bot asks before it acts for you (HQ's ask card): where the message came from, their words, what they attached,
// the question, a button per choice (the bot's pick stands out), Something Else… and what the bot does next. A choice
// with a ready reply only picks it: the reply shows with Send and Edit, and Send answers with both.
Rectangle {
    id: ask
    required property var card
    required property string name
    readonly property bool waiting: card.waiting === true
    property int chosen: -1          // a choice with a ready reply, picked and not yet sent
    property bool other: false
    property bool editing: false
    readonly property var chosenChoice: chosen >= 0 ? card.choices[chosen] : null
    objectName: name
    Layout.fillWidth: true
    implicitHeight: column.implicitHeight + 24
    radius: theme.radius
    color: theme.colors.selection
    border.color: waiting ? theme.accent : "transparent"
    opacity: card.stale ? 0.7 : 1

    ColumnLayout {
        id: column
        anchors.fill: parent
        anchors.margins: 12
        spacing: 6
        Label {
            Layout.fillWidth: true
            visible: text.length > 0
            color: theme.colors.muted
            elide: Text.ElideRight
            text: [ask.card.app, ask.card.source].filter(s => s && s.length > 0).join(" · ")
        }
        RowLayout {
            Layout.fillWidth: true
            visible: (ask.card.quote || "").length > 0
            spacing: 8
            Rectangle {
                Layout.fillHeight: true
                implicitWidth: 3
                radius: 1.5
                color: theme.colors.muted
            }
            Label {
                objectName: ask.name + "-quote"
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: ask.card.quote || ""
            }
        }
        Repeater {
            model: ask.card.attachments || []
            delegate: Label {
                required property var modelData
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: theme.colors.muted
                text: "📎 " + modelData.name + (modelData.note.length > 0 ? " · " + modelData.note : "")
            }
        }
        Button {
            objectName: ask.name + "-link"
            visible: (ask.card.link || "").length > 0
            flat: true
            text: ask.card.linkTitle || ""
            onClicked: backend.openShoppingLink(ask.card.link)
        }
        Label {
            objectName: ask.name + "-question"
            Layout.fillWidth: true
            Layout.topMargin: 4
            wrapMode: Text.Wrap
            font.bold: true
            text: ask.card.question || ""
        }
        Flow {
            Layout.fillWidth: true
            visible: ask.waiting
            spacing: 8
            Repeater {
                model: ask.card.choices || []
                delegate: Loader {
                    required property var modelData
                    required property int index
                    sourceComponent: modelData.recommended ? pickButton : plainButton
                    Component {
                        id: pickButton
                        AccentButton {
                            objectName: ask.name + "-choice-" + index
                            text: modelData.label
                            highlighted: ask.chosen === index
                            onClicked: ask.choose(index)
                        }
                    }
                    Component {
                        id: plainButton
                        Button {
                            objectName: ask.name + "-choice-" + index
                            text: modelData.label
                            highlighted: ask.chosen === index
                            onClicked: ask.choose(index)
                        }
                    }
                }
            }
            Button {
                objectName: ask.name + "-other"
                flat: true
                text: qsTr("Something Else…")
                onClicked: {
                    ask.chosen = -1
                    ask.other = true
                    otherWords.forceActiveFocus()
                }
            }
        }
        Label {
            Layout.fillWidth: true
            visible: ask.waiting && (ask.card.why || "").length > 0
            wrapMode: Text.Wrap
            color: theme.colors.muted
            font.italic: true
            text: ask.card.why || ""
        }
        // Your own words, for Something Else….
        RowLayout {
            Layout.fillWidth: true
            visible: ask.waiting && ask.other
            TextField {
                id: otherWords
                objectName: ask.name + "-other-words"
                Layout.fillWidth: true
                placeholderText: qsTr("Tell the bot what to do")
                onAccepted: otherSend.clicked()
            }
            AccentButton {
                id: otherSend
                objectName: ask.name + "-other-send"
                enabled: otherWords.text.trim().length > 0
                text: qsTr("Send")
                onClicked: backend.answerAsk(ask.card.callId, -1, otherWords.text, false)
            }
        }
        // A picked choice's ready reply, with Send and Edit; or the reply that went.
        ColumnLayout {
            Layout.fillWidth: true
            visible: (ask.waiting && ask.chosenChoice !== null) || (ask.card.sentReply || "").length > 0
            spacing: 4
            Label {
                Layout.fillWidth: true
                color: theme.colors.muted
                text: ask.card.replyHeading || ""
            }
            TextArea {
                id: replyWords
                objectName: ask.name + "-reply"
                Layout.fillWidth: true
                readOnly: !ask.waiting || !ask.editing
                wrapMode: TextEdit.Wrap
                selectByMouse: true
                background: Item {}
                color: theme.foreground
                text: ask.waiting ? (ask.chosenChoice ? ask.chosenChoice.reply : "") : (ask.card.sentReply || "")
            }
            RowLayout {
                visible: ask.waiting
                Layout.fillWidth: true
                Item { Layout.fillWidth: true }
                Button {
                    objectName: ask.name + "-edit"
                    text: ask.editing ? qsTr("Undo Edits") : qsTr("Edit")
                    onClicked: {
                        if (ask.editing)
                            replyWords.text = ask.chosenChoice.reply
                        ask.editing = !ask.editing
                        if (ask.editing)
                            replyWords.forceActiveFocus()
                    }
                }
                AccentButton {
                    objectName: ask.name + "-send"
                    enabled: replyWords.text.trim().length > 0
                    text: qsTr("Send")
                    onClicked: backend.answerAsk(ask.card.callId, ask.chosen, replyWords.text, true)
                }
            }
        }
        Label {
            Layout.fillWidth: true
            visible: ask.waiting && (ask.card.then || "").length > 0
            wrapMode: Text.Wrap
            color: theme.colors.muted
            text: ask.card.then || ""
        }
        Label {
            objectName: ask.name + "-status"
            visible: !ask.waiting
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            color: ask.card.answered ? theme.colors.green : theme.colors.muted
            text: ask.card.statusText || ""
        }
    }

    // A choice without a ready reply answers at once; one with a reply shows it first.
    function choose(index) {
        const choice = ask.card.choices[index]
        ask.other = false
        ask.editing = false
        if (choice.reply.length > 0) {
            ask.chosen = index
            return
        }
        backend.answerAsk(ask.card.callId, index, "", false)
    }
}
