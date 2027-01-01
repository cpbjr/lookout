// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// What it may do, as HQ 2's Bot editor has it (docs/own-bots.md): Ask first, Work in its folder or Full access, and
// Auto-approve all requests, which needs Full access. Each choice saves at once. Full access and Auto-approve each ask
// in a dialog of their own first; a lower level takes them back at once, also from a reply under way.
ColumnLayout {
    id: access
    objectName: "ownBotsAccess"
    required property var own
    spacing: 4
    readonly property string level: own.bot && own.bot.access ? own.bot.access : "ask"
    readonly property bool automatic: !!(own.bot && own.bot.auto_approve)
    readonly property string botName: own.bot && own.bot.display_name ? own.bot.display_name : own.botName
    readonly property var levels: [
        { value: "ask", name: qsTr("Ask first"), detail: qsTr("Reads its folder. Asks before changing files, running commands or opening websites.") },
        { value: "folder", name: qsTr("Work in its folder"), detail: qsTr("Can change files in its folder and open public websites without asking. Asks before running commands.") },
        { value: "full", name: qsTr("Full access"), detail: qsTr("Can change files in its folder, open websites and run commands on this computer without asking. A command can read, change or delete any of your files.") }]
    // What the dialog is asking about: "full", or "auto" for Auto-approve all requests.
    property string asking: ""
    // Where to go back to when Auto-approve comes off, if it raised the level on its way in.
    property string before: ""

    function choose(value) {
        if (value === level && !automatic)
            return
        if (value === "full" && level !== "full") {
            asking = "full"
            confirm.open()
            return
        }
        own.saveAccess(value, false, false, false)
    }
    function setAutomatic(on) {
        if (on === automatic)
            return
        if (on) {
            before = level
            asking = "auto"
            confirm.open()
            return
        }
        // Off keeps Full access, unless Auto-approve is what raised it just now.
        own.saveAccess(before.length > 0 ? before : "full", false, false, false)
        before = ""
    }

    Label {
        text: qsTr("What it may do")
        color: theme.colors.muted
        font.pixelSize: 12
        font.bold: true
    }
    Repeater {
        model: access.levels
        delegate: RadioButton {
            required property var modelData
            objectName: "ownBotsAccess-" + modelData.value
            Layout.fillWidth: true
            checked: access.level === modelData.value
            enabled: !access.own.busy
            contentItem: ColumnLayout {
                spacing: 0
                Label { leftPadding: 28; text: modelData.name }
                Label {
                    Layout.fillWidth: true
                    leftPadding: 28
                    wrapMode: Text.Wrap
                    color: theme.colors.muted
                    font.pixelSize: 12
                    text: modelData.detail
                }
            }
            onClicked: {
                checked = Qt.binding(() => access.level === modelData.value)
                access.choose(modelData.value)
            }
        }
    }
    Switch {
        objectName: "ownBotsAutoApprove"
        Layout.fillWidth: true
        text: qsTr("Auto-approve all requests")
        checked: access.automatic
        enabled: !access.own.busy
        onClicked: {
            const wanted = checked
            checked = Qt.binding(() => access.automatic)
            access.setAutomatic(wanted)
        }
    }
    Label {
        Layout.fillWidth: true
        wrapMode: Text.Wrap
        color: theme.colors.muted
        font.pixelSize: 12
        text: qsTr("Gives this Bot Full access. It can run commands, save skills and notes, make tiles and change your tasks without asking, even on a schedule.")
    }
    Label {
        objectName: "ownBotsAccessHint"
        Layout.fillWidth: true
        wrapMode: Text.Wrap
        color: theme.colors.muted
        font.pixelSize: 12
        visible: !access.automatic || access.before.length === 0 || access.before === "full"
        text: access.automatic ? qsTr("Turning this off keeps Full access. Choose Ask first to review file changes and commands.")
                               : qsTr("Even with Full access, Lookout asks before it saves a skill, and before it makes a tile or changes your tasks after reading a web page, while auto-approval is off.")
    }
    Dialog {
        id: confirm
        objectName: "ownBotsAccessConfirm"
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        width: Math.min(parent ? parent.width - 40 : 440, 440)
        title: access.asking === "auto" ? qsTr("Auto-approve every request from %1?").arg(access.botName)
                                        : qsTr("Give %1 Full access?").arg(access.botName)
        ColumnLayout {
            anchors.fill: parent
            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: access.asking === "auto"
                      ? qsTr("Nothing it does will ask you first: commands, files, pages, skills, notes, tiles and tasks, in chats and on a schedule. Turn it off here whenever you like.")
                      : qsTr("It can run commands on this computer without asking, and a command can read, change or delete any of your files. Choose Ask first again whenever you like.")
            }
        }
        footer: DialogButtonBox {
            Button {
                text: qsTr("Cancel")
                DialogButtonBox.buttonRole: DialogButtonBox.RejectRole
            }
            Button {
                objectName: "ownBotsAccessConfirmYes"
                text: access.asking === "auto" ? qsTr("Auto-Approve") : qsTr("Give Full Access")
                DialogButtonBox.buttonRole: DialogButtonBox.AcceptRole
            }
        }
        onAccepted: {
            if (access.asking === "auto")
                access.own.saveAccess("full", true, access.level !== "full", true)
            else
                access.own.saveAccess("full", false, true, false)
            access.asking = ""
        }
        onRejected: {
            if (access.asking === "auto")
                access.before = ""
            access.asking = ""
        }
    }
}
