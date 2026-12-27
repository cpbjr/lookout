// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// The Update Hermes sheet: what it updates and from which version, What's New, the update channel, and Update asked
// here first; then its steps from the update's own log, and an end in words that are true.
Dialog {
    id: sheet
    objectName: "updateSheet"
    readonly property var update: backend.updateSheet
    visible: update.open
    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(520, parent ? parent.width - 48 : 520)
    modal: true
    closePolicy: Popup.CloseOnEscape
    onClosed: if (update.open) update.close()
    title: update.phase === "ended" || update.phase === "working" ? "" : qsTr("Update Hermes")
    background: Rectangle { color: theme.background; border.color: theme.colors.selection; radius: theme.radius }

    contentItem: ColumnLayout {
        spacing: 10
        Label {
            objectName: "updateHeadline"
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            text: sheet.update.headline
            font.pixelSize: 18
            font.bold: true
        }
        Label {
            objectName: "updateVersions"
            visible: text.length > 0
            text: sheet.update.versions
            color: theme.colors.muted
        }
        Label {
            objectName: "updateLine"
            visible: text.length > 0
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            text: sheet.update.line
        }
        Label {
            objectName: "updateNote"
            visible: text.length > 0 && sheet.update.phase !== "ended"
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            color: theme.colors.orange
            text: sheet.update.note
        }
        // What to run on a computer whose Hermes can't update itself.
        RowLayout {
            visible: sheet.update.command.length > 0
            Layout.fillWidth: true
            Label {
                objectName: "updateCommand"
                Layout.fillWidth: true
                text: sheet.update.command
                font.family: "monospace"
                wrapMode: Text.WrapAnywhere
            }
            Button {
                objectName: "updateCopyCommand"
                flat: true
                font.capitalization: Font.MixedCase
                text: qsTr("Copy Command")
                onClicked: sheet.update.copy(sheet.update.command)
            }
        }

        // The update channel, on an install that can switch.
        RowLayout {
            visible: sheet.update.canSelectChannel || sheet.update.changingChannel
            Layout.fillWidth: true
            Label { text: qsTr("Update Channel"); Layout.fillWidth: true }
            ComboBox {
                id: channelBox
                objectName: "updateChannel"
                readonly property var keys: ["stable", "canary", "main"]
                model: [qsTr("Stable"), qsTr("Canary"), qsTr("Main")]
                currentIndex: Math.max(0, model.indexOf(sheet.update.channel))
                enabled: !sheet.update.changingChannel
                onActivated: (index) => sheet.update.selectChannel(keys[index])
            }
        }
        Label {
            objectName: "updateChannelError"
            visible: text.length > 0
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            color: theme.colors.red
            text: sheet.update.channelError
        }

        // What's New.
        ColumnLayout {
            visible: sheet.update.notes.length > 0 && sheet.update.phase === "asking"
            Layout.fillWidth: true
            spacing: 2
            Label { text: qsTr("What’s New"); font.bold: true }
            Repeater {
                model: sheet.update.notes
                delegate: Label {
                    required property var modelData
                    required property int index
                    objectName: "updateNote-" + index
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    text: "•  " + modelData.summary
                }
            }
            Label {
                visible: sheet.update.moreNotes > 0
                text: qsTr("And %1 more.").arg(sheet.update.moreNotes)
                color: theme.colors.muted
                font.pixelSize: 12
            }
        }

        // The steps.
        ColumnLayout {
            visible: sheet.update.steps.length > 0
            Layout.fillWidth: true
            spacing: 4
            Repeater {
                model: sheet.update.steps
                delegate: RowLayout {
                    required property var modelData
                    objectName: "updateStep-" + modelData.id
                    property string stepState: modelData.state
                    Layout.fillWidth: true
                    Label {
                        Layout.preferredWidth: 20
                        text: modelData.state === "done" ? "✓" : modelData.state === "active" ? "●"
                            : modelData.state === "failed" ? "✗" : modelData.state === "skipped" ? "–" : "○"
                        color: modelData.state === "done" ? theme.colors.green : modelData.state === "failed" ? theme.colors.red
                             : modelData.state === "active" ? theme.accent : theme.colors.muted
                    }
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 0
                        Label { text: modelData.title; font.bold: modelData.state === "active" }
                        Label {
                            visible: modelData.detail.length > 0
                            Layout.fillWidth: true
                            wrapMode: Text.Wrap
                            text: modelData.detail
                            color: theme.colors.muted
                            font.pixelSize: 12
                        }
                    }
                }
            }
        }

        Label {
            objectName: "updateCancelError"
            visible: sheet.update.cancelError.length > 0
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            color: theme.colors.red
            text: visible ? qsTr("Couldn’t Cancel the Update") + "\n" + sheet.update.cancelError : ""
        }

        RowLayout {
            Layout.alignment: Qt.AlignRight
            Button {
                objectName: "updateCancel"
                visible: sheet.update.canCancelUpdate || sheet.update.cancelling
                flat: true
                font.capitalization: Font.MixedCase
                text: sheet.update.cancelling ? qsTr("Cancelling…") : qsTr("Cancel Update")
                enabled: !sheet.update.cancelling
                onClicked: sheet.update.cancelUpdate()
            }
            Button {
                objectName: "updateCopyDetails"
                visible: sheet.update.phase === "ended" && sheet.update.endKind !== "upToDate"
                flat: true
                font.capitalization: Font.MixedCase
                text: qsTr("Copy Details")
                onClicked: sheet.update.copyDetails()
            }
            Button {
                objectName: "updateTryAgain"
                visible: sheet.update.canTryAgain
                flat: true
                font.capitalization: Font.MixedCase
                text: qsTr("Try Again")
                onClicked: sheet.update.checkAgain()
            }
            Button {
                objectName: "updateClose"
                flat: sheet.update.phase === "asking"
                font.capitalization: Font.MixedCase
                text: sheet.update.phase === "asking" ? qsTr("Not Now") : sheet.update.phase === "ended" ? qsTr("Done") : qsTr("Hide")
                onClicked: sheet.update.close()
            }
            Button {
                objectName: "updateGo"
                visible: sheet.update.phase === "asking"
                highlighted: true
                font.capitalization: Font.MixedCase
                text: qsTr("Update")
                enabled: backend.status === "connected" && !sheet.update.changingChannel
                onClicked: sheet.update.confirm()
            }
        }
    }
}
