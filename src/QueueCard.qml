// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// The messages waiting for the running reply to end, above the composer (HQ's spec 3x-composer, §15 and §16).
// Every row can be sent now, stopped and sent, edited or deleted. Nothing here takes the keyboard's focus,
// so a draft in the composer stays where it is.
Rectangle {
    id: card
    objectName: "queueCard"
    // Edit: the composer takes the row's words, and gives back its draft when the edit ends.
    signal editRequested(string queueId)

    readonly property var queue: backend.queue
    readonly property int waiting: queue.count
    visible: waiting > 0
    implicitHeight: column.implicitHeight + 16
    radius: theme.radius
    color: theme.colors.selection

    readonly property string header: {
        if (queue.paused)
            return waiting === 1 ? qsTr("Queue paused") : qsTr("Queue paused · %n messages", "", waiting)
        if (backend.busy)
            return waiting === 1 ? qsTr("Queued · sends after this reply") : qsTr("%n queued · send after this reply", "", waiting)
        return waiting === 1 ? qsTr("Queued") : qsTr("%n queued", "", waiting)
    }
    // Send now while a reply runs puts the words into it, so only words it can take get the button.
    function canSendNow(steerable, sending) {
        if (sending || queue.editingId !== "")
            return false
        return backend.busy ? backend.canSteer && steerable : backend.ready
    }

    ColumnLayout {
        id: column
        anchors.fill: parent
        anchors.margins: 8
        spacing: 4

        RowLayout {
            Layout.fillWidth: true
            Label {
                objectName: "queueHeader"
                Layout.fillWidth: true
                text: card.header
                color: theme.colors.muted
                elide: Text.ElideRight
            }
            Button {
                objectName: "queueResume"
                visible: card.queue.paused
                flat: true
                focusPolicy: Qt.NoFocus
                font.capitalization: Font.MixedCase
                text: qsTr("Resume")
                Accessible.name: qsTr("Resume queue")
                onClicked: backend.resumeQueue()
            }
        }

        ScrollView {
            id: rows
            Layout.fillWidth: true
            // Past four rows the list scrolls inside the card, so the chat above keeps its room.
            Layout.preferredHeight: Math.min(list.contentHeight, 4 * 44)
            contentWidth: availableWidth
            ListView {
                id: list
                objectName: "queueRows"
                model: card.queue
                interactive: contentHeight > height
                spacing: 2
                delegate: RowLayout {
                    id: row
                    required property string queueId
                    required property string text
                    required property bool sending
                    required property bool editing
                    required property bool steerable
                    readonly property bool sendable: card.canSendNow(steerable, sending)
                    width: ListView.view.width
                    spacing: 8

                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 0
                        Label {
                            Layout.fillWidth: true
                            text: row.text
                            textFormat: Text.PlainText
                            wrapMode: Text.Wrap
                            maximumLineCount: 3
                            elide: Text.ElideRight
                            TapHandler { onTapped: rowMenu.popup() }
                        }
                        Label {
                            visible: row.sending || row.editing
                            text: row.sending ? qsTr("Sending…") : qsTr("Editing")
                            color: theme.colors.muted
                            font.pixelSize: Math.round(win.font.pixelSize * 0.85)
                        }
                    }
                    Button {
                        objectName: "queueSendNow"
                        visible: row.sendable
                        flat: true
                        focusPolicy: Qt.NoFocus
                        font.capitalization: Font.MixedCase
                        text: qsTr("Send now")
                        onClicked: backend.sendQueuedNow(row.queueId)
                    }
                    Button {
                        objectName: "queueMore"
                        flat: true
                        focusPolicy: Qt.NoFocus
                        text: "⋯"
                        Accessible.name: qsTr("More")
                        onClicked: rowMenu.popup(this, 0, height)
                    }
                    Menu {
                        id: rowMenu
                        // A thread beside the running reply: it answers this at once, and the reply goes on.
                        MenuItem {
                            id: threadItem
                            objectName: "queueThread"
                            text: qsTr("Send in a thread")
                            enabled: row.steerable && !row.sending && card.queue.editingId === "" && backend.ready
                            onTriggered: backend.sendQueuedInThread(row.queueId)
                            contentItem: ColumnLayout {
                                spacing: 2
                                Label { text: threadItem.text; font.bold: true; opacity: threadItem.enabled ? 1 : 0.5 }
                                Label {
                                    text: qsTr("Starts a new thread with this message")
                                    color: theme.colors.muted
                                    font.pixelSize: 12
                                }
                            }
                        }
                        MenuItem {
                            text: qsTr("Send now")
                            enabled: row.sendable
                            onTriggered: backend.sendQueuedNow(row.queueId)
                        }
                        MenuItem {
                            text: qsTr("Stop and send")
                            visible: backend.busy
                            height: visible ? implicitHeight : 0
                            enabled: !row.sending && card.queue.editingId === ""
                            onTriggered: backend.stopAndSend(row.queueId)
                        }
                        MenuItem {
                            text: qsTr("Edit")
                            enabled: !row.sending && card.queue.editingId === ""
                            onTriggered: card.editRequested(row.queueId)
                        }
                        MenuItem {
                            text: qsTr("Delete")
                            enabled: !row.sending
                            onTriggered: backend.deleteQueued(row.queueId)
                        }
                    }
                }
            }
        }
    }
}
