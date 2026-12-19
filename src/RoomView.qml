// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// A group chat on screen (HQ's spec 3x-groups, §7.13): one timeline of what you said and what each bot said, with
// its head and name over the first of its run; who is replying over the composer; Stop while a round runs.
ColumnLayout {
    id: room
    objectName: "roomView"
    spacing: 8
    function focusComposer() { roomComposer.forceActiveFocus() }
    function showInfo() { roomInfo.show() }
    function sendComposer() {
        if (backend.groups.send(roomComposer.text))
            roomComposer.clear()
    }

    ListView {
        id: roomList
        objectName: "roomMessages"
        Layout.fillWidth: true
        Layout.fillHeight: true
        clip: true
        spacing: 10
        model: backend.groups.messages
        property bool following: true
        onCountChanged: if (following) Qt.callLater(positionViewAtEnd)
        onMovementEnded: following = atYEnd
        ScrollBar.vertical: ScrollBar {}

        delegate: Item {
            id: entry
            required property int index
            required property string entryId
            required property string kind
            required property string name
            required property string head
            required property string text
            required property string time
            required property string undelivered
            required property bool first
            readonly property bool mine: kind === "user"
            width: roomList.width
            height: column.implicitHeight

            ColumnLayout {
                id: column
                width: parent.width
                spacing: 4
                // A bot's head and name over the first of its run, as HQ draws a bubble from another bot.
                RowLayout {
                    visible: entry.first && !entry.mine
                    spacing: 8
                    Image {
                        objectName: "roomHead-" + entry.index
                        visible: entry.head.length > 0
                        Layout.preferredWidth: 24
                        Layout.preferredHeight: 24
                        sourceSize: Qt.size(48, 48)
                        source: entry.head.length > 0 ? entry.head + (theme.light ? "" : "&dark=1") : ""
                    }
                    Label {
                        objectName: "roomName-" + entry.index
                        text: entry.name
                        font.bold: true
                        font.pixelSize: 13
                    }
                    Label {
                        text: entry.time
                        color: theme.colors.muted
                        font.pixelSize: 12
                    }
                }
                Rectangle {
                    objectName: "roomBubble-" + entry.index
                    Layout.alignment: entry.mine ? Qt.AlignRight : Qt.AlignLeft
                    Layout.leftMargin: entry.mine ? 0 : 32
                    Layout.preferredWidth: Math.min(words.implicitWidth + 24, room.width * 0.8)
                    Layout.preferredHeight: words.implicitHeight + 16
                    radius: theme.radius
                    color: entry.mine ? theme.colors.selection : "transparent"
                    border.color: entry.undelivered.length > 0 ? theme.colors.red : "transparent"
                    TextEdit {
                        id: words
                        anchors.fill: parent
                        anchors.margins: 8
                        anchors.leftMargin: 12
                        anchors.rightMargin: 12
                        readonly property bool rich: entry.kind === "member"
                        text: entry.text
                        textFormat: rich ? TextEdit.MarkdownText : TextEdit.PlainText
                        wrapMode: TextEdit.Wrap
                        readOnly: true
                        selectByMouse: true
                        color: theme.foreground
                        selectionColor: theme.accent
                        onTextChanged: if (rich) Qt.callLater(() => { if (typeof theme !== "undefined") theme.styleReply(words.textDocument) })
                        Component.onCompleted: if (rich) theme.styleReply(words.textDocument)
                        onLinkActivated: link => {
                            if (/^https?:\/\//i.test(link))
                                Qt.openUrlExternally(link)
                        }
                        HoverHandler {
                            enabled: words.hoveredLink.length > 0
                            cursorShape: Qt.PointingHandCursor
                        }
                    }
                }
                // Your send that didn't reach the room: why, and what you can do about it.
                RowLayout {
                    visible: entry.undelivered.length > 0
                    Layout.alignment: Qt.AlignRight
                    spacing: 6
                    Label {
                        text: qsTr("Not delivered: %1").arg(entry.undelivered)
                        color: theme.colors.red
                        font.pixelSize: 12
                    }
                    Button {
                        objectName: "roomRetry-" + entry.index
                        flat: true
                        text: qsTr("Try Again")
                        onClicked: backend.groups.retry(entry.entryId)
                    }
                    Button {
                        objectName: "roomDiscard-" + entry.index
                        flat: true
                        text: qsTr("Delete")
                        onClicked: backend.groups.discard(entry.entryId)
                    }
                }
            }
        }

        Label {
            objectName: "roomEmpty"
            anchors.centerIn: parent
            visible: roomList.count === 0
            width: parent.width * 0.7
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
            color: theme.colors.muted
            text: qsTr("Say something to %1. Each bot answers in turn.").arg(backend.groups.openMembers.join(", "))
        }
    }

    // A bot waiting on your answer before it runs something: what, and Allow Once or Deny, as HQ asks in a room.
    Repeater {
        model: backend.groups.openPending
        delegate: Rectangle {
            required property int index
            required property var modelData
            objectName: "roomAsk-" + index
            Layout.fillWidth: true
            implicitHeight: askColumn.implicitHeight + 24
            radius: theme.radius
            color: "transparent"
            border.color: theme.accent
            ColumnLayout {
                id: askColumn
                anchors.fill: parent
                anchors.margins: 12
                spacing: 6
                RowLayout {
                    spacing: 8
                    Image {
                        Layout.preferredWidth: 24
                        Layout.preferredHeight: 24
                        sourceSize: Qt.size(48, 48)
                        source: modelData.head + (theme.light ? "" : "&dark=1")
                    }
                    Label {
                        text: modelData.approval ? qsTr("%1 asks to run a command").arg(modelData.name)
                                                 : qsTr("%1 is waiting on you").arg(modelData.name)
                        font.bold: true
                    }
                }
                Label {
                    visible: modelData.description.length > 0
                    Layout.fillWidth: true
                    text: modelData.description
                    wrapMode: Text.Wrap
                }
                TextEdit {
                    visible: modelData.command.length > 0
                    Layout.fillWidth: true
                    text: modelData.command
                    font.family: "monospace"
                    wrapMode: TextEdit.WrapAnywhere
                    readOnly: true
                    selectByMouse: true
                    color: theme.foreground
                }
                Label {
                    visible: !modelData.canAllow && !modelData.canDeny
                    Layout.fillWidth: true
                    text: qsTr("Answer this in Hermes Desktop or HQ.")
                    color: theme.colors.muted
                    wrapMode: Text.Wrap
                }
                RowLayout {
                    spacing: 8
                    AccentButton {
                        objectName: "roomAllow-" + index
                        visible: modelData.canAllow
                        text: qsTr("Allow Once")
                        onClicked: backend.groups.approve(modelData.id, true)
                    }
                    Button {
                        objectName: "roomDeny-" + index
                        visible: modelData.canDeny
                        flat: true
                        font.capitalization: Font.MixedCase
                        text: qsTr("Deny")
                        onClicked: backend.groups.approve(modelData.id, false)
                    }
                }
            }
        }
    }

    // The bots stopped at the room's round limit.
    RowLayout {
        objectName: "roomPaused"
        Layout.fillWidth: true
        visible: backend.groups.openPaused
        spacing: 8
        Label {
            Layout.fillWidth: true
            text: qsTr("The bots paused here, at this group chat's round limit.")
            color: theme.colors.muted
            wrapMode: Text.Wrap
        }
        Button {
            objectName: "roomContinue"
            text: qsTr("Continue")
            font.capitalization: Font.MixedCase
            onClicked: backend.groups.continueRound()
        }
    }

    Label {
        objectName: "roomTyping"
        Layout.fillWidth: true
        visible: backend.groups.running
        text: backend.groups.openLine
        color: theme.colors.muted
        font.pixelSize: 12
        elide: Text.ElideRight
    }

    RowLayout {
        Layout.fillWidth: true
        spacing: 8
        ScrollView {
            Layout.fillWidth: true
            Layout.maximumHeight: 160
            TextArea {
                id: roomComposer
                objectName: "roomComposer"
                placeholderText: qsTr("Message %1").arg(backend.groups.openName)
                wrapMode: TextArea.Wrap
                Keys.onReturnPressed: (event) => {
                    if (event.modifiers & Qt.ShiftModifier)
                        event.accepted = false
                    else
                        room.sendComposer()
                }
                Keys.onEnterPressed: room.sendComposer()
            }
        }
        Button {
            objectName: "roomStop"
            visible: backend.groups.running
            font.capitalization: Font.MixedCase
            text: qsTr("Stop")
            onClicked: backend.groups.stop()
        }
        AccentButton {
            objectName: "roomSend"
            text: qsTr("Send")
            enabled: roomComposer.text.trim().length > 0
            onClicked: room.sendComposer()
        }
    }
    // Group Info: who is in the room, what it is for and the notes its bots share, and its name.
    Dialog {
        id: roomInfo
        objectName: "roomInfo"
        function show() {
            purposeField.text = backend.groups.openPurpose
            notesField.text = backend.groups.openNotes
            infoName.text = backend.groups.openName
            open()
        }
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        width: Math.min(room.width, 460)
        title: qsTr("Group info")
        background: Rectangle {
            color: theme.background
            border.color: theme.colors.selection
            radius: theme.radius
        }
        footer: DialogButtonBox {
            Button {
                text: qsTr("Cancel")
                flat: true
                font.capitalization: Font.MixedCase
                DialogButtonBox.buttonRole: DialogButtonBox.RejectRole
            }
            AccentButton {
                objectName: "roomInfoSave"
                text: qsTr("Save")
                DialogButtonBox.buttonRole: DialogButtonBox.AcceptRole
            }
        }
        ColumnLayout {
            width: roomInfo.availableWidth
            spacing: 6
            Label {
                text: qsTr("Name")
                color: theme.colors.muted
                font.pixelSize: 12
            }
            TextField {
                id: infoName
                objectName: "roomInfoName"
                Layout.fillWidth: true
                maximumLength: 64
                selectByMouse: true
            }
            Label {
                text: qsTr("Bots")
                color: theme.colors.muted
                font.pixelSize: 12
            }
            Repeater {
                model: backend.groups.openMembers
                delegate: RowLayout {
                    required property int index
                    required property string modelData
                    spacing: 8
                    Image {
                        Layout.preferredWidth: 24
                        Layout.preferredHeight: 24
                        sourceSize: Qt.size(48, 48)
                        source: (backend.groups.openFaces[index] || "") + (theme.light ? "" : "&dark=1")
                        visible: index < backend.groups.openFaces.length
                    }
                    Label { text: modelData }
                }
            }
            Label {
                text: qsTr("What it's for")
                color: theme.colors.muted
                font.pixelSize: 12
            }
            TextField {
                id: purposeField
                objectName: "roomInfoPurpose"
                Layout.fillWidth: true
                maximumLength: 500
                selectByMouse: true
            }
            Label {
                text: qsTr("Shared notes, which every bot here reads")
                color: theme.colors.muted
                font.pixelSize: 12
            }
            ScrollView {
                Layout.fillWidth: true
                Layout.preferredHeight: 120
                TextArea {
                    id: notesField
                    objectName: "roomInfoNotes"
                    wrapMode: TextArea.Wrap
                    selectByMouse: true
                }
            }
        }
        onAccepted: {
            if (infoName.text.trim() !== backend.groups.openName)
                backend.groups.rename(backend.groups.openKey, infoName.text)
            if (purposeField.text !== backend.groups.openPurpose || notesField.text !== backend.groups.openNotes)
                backend.groups.setContext(purposeField.text, notesField.text)
        }
    }
}
