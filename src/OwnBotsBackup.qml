// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import QtQuick.Layouts

// Backup for Bots on this computer (docs/own-bots.md, step 4d), as HQ 2's: Back Up writes one encrypted file with
// every Bot, chat, note, job, task and folder, under a password of 12 characters or more that Lookout never keeps.
// Restore brings one back into a Lookout that keeps nothing yet. Erase Everything forgets it all, asked first.
ColumnLayout {
    id: backup
    objectName: "ownBotsBackup"
    required property var own
    spacing: 6

    Label {
        text: qsTr("Backup")
        color: theme.colors.muted
        font.pixelSize: 12
        font.bold: true
    }
    TextField {
        id: secret
        objectName: "ownBotsBackupPassword"
        Layout.fillWidth: true
        echoMode: TextInput.Password
        placeholderText: qsTr("Backup password, 12 characters or more")
    }
    RowLayout {
        Layout.fillWidth: true
        Button {
            objectName: "ownBotsBackUp"
            flat: true
            font.capitalization: Font.MixedCase
            text: qsTr("Back Up…")
            enabled: secret.text.trim().length >= 12 && !backup.own.busy
            onClicked: savePicker.open()
        }
        Button {
            objectName: "ownBotsRestore"
            flat: true
            font.capitalization: Font.MixedCase
            text: qsTr("Restore…")
            enabled: secret.text.trim().length >= 12 && !backup.own.busy
            onClicked: openPicker.open()
        }
        Item { Layout.fillWidth: true }
        Button {
            objectName: "ownBotsErase"
            flat: true
            font.capitalization: Font.MixedCase
            text: qsTr("Erase Everything…")
            enabled: !backup.own.busy
            onClicked: eraseAsk.open()
        }
    }
    FileDialog {
        id: savePicker
        objectName: "ownBotsBackupPicker"
        title: qsTr("Back Up Bots on This Computer")
        fileMode: FileDialog.SaveFile
        nameFilters: [qsTr("Lookout backups (*.lookout-backup)")]
        onAccepted: {
            backup.own.backUp(selectedFile, secret.text)
            secret.text = ""
        }
    }
    FileDialog {
        id: openPicker
        objectName: "ownBotsRestorePicker"
        title: qsTr("Restore Bots on This Computer")
        fileMode: FileDialog.OpenFile
        nameFilters: [qsTr("Lookout backups (*.lookout-backup)")]
        onAccepted: {
            backup.own.restore(selectedFile, secret.text)
            secret.text = ""
        }
    }
    Dialog {
        id: eraseAsk
        objectName: "ownBotsEraseAsk"
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        width: Math.min(parent ? parent.width - 40 : 420, 420)
        title: qsTr("Erase everything?")
        ColumnLayout {
            anchors.fill: parent
            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: qsTr("Every Bot on this computer, its chats, notes, jobs, tasks, spending and keys are forgotten. This can't be undone; a backup can bring them back.")
            }
            CheckBox {
                id: trashFolders
                objectName: "ownBotsEraseFolders"
                text: qsTr("Also put the Bots' folders in the trash")
            }
        }
        footer: DialogButtonBox {
            Button {
                text: qsTr("Cancel")
                DialogButtonBox.buttonRole: DialogButtonBox.RejectRole
            }
            Button {
                objectName: "ownBotsEraseConfirm"
                text: qsTr("Erase")
                DialogButtonBox.buttonRole: DialogButtonBox.AcceptRole
            }
        }
        onAccepted: backup.own.erase(trashFolders.checked)
        onOpened: trashFolders.checked = false
    }
}
