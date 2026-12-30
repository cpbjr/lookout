// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// The recorder, in the message field's place (HQ's spec 1x-voice §3.5): held, the time and "Slide to cancel";
// hands-free, Delete, the time, the live wave and Stop; in review, Play, the memo's shape and its length.
Item {
    id: bar
    objectName: "memoBar"
    readonly property var memo: backend.memo
    readonly property var player: backend.memoPlayer
    implicitHeight: 40

    RowLayout {
        anchors.fill: parent
        spacing: 8

        // Holding: the red dot, the time, and how to cancel.
        RowLayout {
            visible: bar.memo.phase === "holding"
            Layout.fillWidth: true
            spacing: 8
            Rectangle {
                width: 10
                height: 10
                radius: 5
                color: theme.colors.red
                SequentialAnimation on opacity {
                    running: bar.memo.phase === "holding"
                    loops: Animation.Infinite
                    NumberAnimation { to: 0.35; duration: 500; easing.type: Easing.InOutQuad }
                    NumberAnimation { to: 1; duration: 500; easing.type: Easing.InOutQuad }
                }
            }
            Label {
                objectName: "memoTime"
                text: bar.memo.time
                font.bold: true
                font.pixelSize: 17
                color: bar.memo.nearLimit ? theme.colors.orange : theme.colors.foreground
            }
            Label {
                objectName: "memoSlide"
                Layout.fillWidth: true
                horizontalAlignment: Text.AlignHCenter
                text: bar.memo.cancelArmed ? qsTr("Release to Cancel") : "‹  " + qsTr("Slide to cancel") + "   ·   " + qsTr("Up to lock")
                font.bold: bar.memo.cancelArmed
                color: bar.memo.cancelArmed ? theme.colors.red : theme.colors.muted
                transform: Translate { x: bar.memo.cancelArmed ? 0 : Math.max(-56, Math.min(0, bar.memo.dx) * 0.5) }
            }
        }

        // Hands-free (and while it saves): Delete, the time and the live wave, Stop.
        RowLayout {
            visible: bar.memo.phase === "locked" || bar.memo.phase === "ending"
            Layout.fillWidth: true
            spacing: 8
            enabled: bar.memo.phase === "locked"
            opacity: enabled ? 1 : 0.4
            Button {
                objectName: "memoDelete"
                flat: true
                focusPolicy: Qt.NoFocus
                text: "🗑"
                Accessible.name: qsTr("Delete Voice Memo")
                onClicked: bar.memo.remove()
            }
            Rectangle { width: 8; height: 8; radius: 4; color: theme.colors.red }
            Label {
                objectName: "memoLockedTime"
                text: bar.memo.time
                font.bold: true
                color: bar.memo.nearLimit ? theme.colors.orange : theme.colors.foreground
            }
            // The newest bar at the end, each 100 ms of what was said.
            Item {
                objectName: "memoWave"
                Layout.fillWidth: true
                Layout.preferredHeight: 30
                clip: true
                Row {
                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: 2
                    Repeater {
                        model: bar.memo.levels
                        delegate: Rectangle {
                            required property var modelData
                            required property int index
                            width: 3
                            radius: 1.5
                            anchors.verticalCenter: parent.verticalCenter
                            height: 3 + Math.pow(Math.max(0, Math.min(1, (modelData - 0.18) / 0.68)), 0.8) * 27
                            color: index > bar.memo.levels.length - 10 ? "#ff5c8a" : theme.colors.red
                            opacity: Math.min(1, 0.15 + index / Math.max(1, bar.memo.levels.length))
                        }
                    }
                }
            }
            Button {
                objectName: "memoStop"
                flat: true
                focusPolicy: Qt.NoFocus
                text: "■"
                Accessible.name: qsTr("Stop Recording")
                onClicked: bar.memo.stop()
            }
        }

        // Review: play it back, then send or delete it.
        RowLayout {
            visible: bar.memo.phase === "review"
            Layout.fillWidth: true
            spacing: 8
            Button {
                objectName: "memoReviewDelete"
                flat: true
                focusPolicy: Qt.NoFocus
                text: "🗑"
                Accessible.name: qsTr("Delete Voice Memo")
                onClicked: bar.memo.remove()
            }
            Button {
                objectName: "memoReviewPlay"
                flat: true
                focusPolicy: Qt.NoFocus
                readonly property bool on: bar.player.playing && bar.player.current === bar.memo.reviewPath
                text: on ? "❚❚" : "▶"
                Accessible.name: on ? qsTr("Pause Voice Memo") : qsTr("Play Voice Memo")
                onClicked: bar.player.toggle(bar.memo.reviewPath)
            }
            MemoWave {
                Layout.fillWidth: true
                Layout.preferredHeight: 24
                path: bar.memo.reviewPath
                count: 40
                barColor: theme.colors.foreground
            }
            Label {
                text: { bar.player.shapesVersion; bar.player.position; return bar.player.timeFor(bar.memo.reviewPath) }
                color: theme.colors.muted
            }
        }
    }

    Dialog {
        id: confirm
        objectName: "memoConfirmDelete"
        modal: true
        anchors.centerIn: Overlay.overlay
        visible: bar.memo.confirmingDelete
        title: qsTr("Delete this %1 voice memo?").arg(bar.memo.time)
        footer: DialogButtonBox {
            Button {
                text: bar.memo.phase === "locked" ? qsTr("Keep Recording") : qsTr("Keep")
                DialogButtonBox.buttonRole: DialogButtonBox.RejectRole
            }
            Button {
                objectName: "memoConfirmDeleteYes"
                text: qsTr("Delete")
                DialogButtonBox.buttonRole: DialogButtonBox.DestructiveRole
                onClicked: bar.memo.confirmDelete(true)
            }
        }
        onRejected: bar.memo.confirmDelete(false)
    }
}
