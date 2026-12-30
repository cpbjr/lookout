// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// A voice memo in the chat (HQ's spec 1x-voice §5): play, its shape, its length and speed, then what was said.
Rectangle {
    id: card
    property var memo: ({})
    property string name: ""
    property bool pending: false
    readonly property var player: backend.memoPlayer
    readonly property bool current: player.current === memo.path
    readonly property bool on: current && player.playing
    property bool open: false
    objectName: name
    radius: theme.radius
    color: theme.colors.selection
    implicitWidth: 300
    implicitHeight: column.implicitHeight + 16

    ColumnLayout {
        id: column
        anchors.fill: parent
        anchors.margins: 8
        spacing: 6

        RowLayout {
            Layout.fillWidth: true
            spacing: 10
            Button {
                objectName: card.name + "-play"
                focusPolicy: Qt.NoFocus
                implicitWidth: 40
                implicitHeight: 40
                text: card.current && card.player.loading ? "…" : card.on ? "❚❚" : "▶"
                Accessible.name: card.on ? qsTr("Pause Voice Memo") : qsTr("Play Voice Memo")
                onClicked: card.player.toggle(card.memo.path)
                background: Rectangle { radius: 20; color: theme.colors.foreground }
                contentItem: Label {
                    text: parent.text
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                    color: theme.colors.selection
                    font.bold: true
                }
            }
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 2
                MemoWave {
                    objectName: card.name + "-wave"
                    Layout.fillWidth: true
                    Layout.preferredHeight: 24
                    path: card.memo.path || ""
                }
                RowLayout {
                    Layout.fillWidth: true
                    Label {
                        objectName: card.name + "-time"
                        Layout.fillWidth: true
                        text: { card.player.shapesVersion; card.player.position; return card.player.timeFor(card.memo.path || "") }
                        font.pixelSize: 12
                        color: theme.colors.muted
                    }
                    Button {
                        objectName: card.name + "-speed"
                        visible: card.on || card.player.speed !== 1
                        flat: true
                        focusPolicy: Qt.NoFocus
                        implicitHeight: 22
                        font.pixelSize: 11
                        font.bold: true
                        text: card.player.speedLabel
                        Accessible.name: qsTr("Playback speed %1. Change").arg(card.player.speedLabel)
                        onClicked: card.player.cycleSpeed()
                    }
                }
            }
        }
        RowLayout {
            visible: { card.player.current; return card.player.failedFor(card.memo.path || "") }
            Label { text: qsTr("Couldn’t load audio"); color: theme.colors.muted; font.pixelSize: 12 }
            Button {
                flat: true
                focusPolicy: Qt.NoFocus
                text: qsTr("Retry")
                onClicked: card.player.retry(card.memo.path)
            }
        }
        Label {
            id: words
            objectName: card.name + "-transcript"
            Layout.fillWidth: true
            wrapMode: Text.WrapAnywhere
            maximumLineCount: card.open ? 1000 : 3
            elide: Text.ElideRight
            textFormat: Text.PlainText
            readonly property string state: card.memo.state || "pending"
            text: state === "text" ? card.memo.transcript
                  : state === "off" ? qsTr("No transcript: speech-to-text is off on your gateway.")
                  : card.pending && state === "pending" ? qsTr("Transcribing…") : qsTr("No transcript")
            color: state === "text" ? theme.colors.foreground : theme.colors.muted
            font.pixelSize: state === "text" ? 14 : 12
        }
        Button {
            objectName: card.name + "-more"
            visible: words.truncated || card.open
            flat: true
            focusPolicy: Qt.NoFocus
            font.pixelSize: 12
            font.bold: true
            text: card.open ? qsTr("Less") : qsTr("More")
            onClicked: card.open = !card.open
        }
    }
}
