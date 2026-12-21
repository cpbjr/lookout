// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Webhooks, under Settings (HQ's spec 3x-morepages §13): the gateway's webhook receiver, each subscription with its
// switch, Copy URL and Delete, and New Webhook, whose secret is shown once.
Item {
    id: page
    objectName: "webhooksView"
    readonly property var hooks: backend.webhooks

    component Field: ColumnLayout {
        property alias text: input.text
        property alias placeholder: input.placeholderText
        property string label
        property string name
        Layout.fillWidth: true
        spacing: 2
        Label { text: label }
        TextField { id: input; objectName: name; Layout.fillWidth: true; selectByMouse: true }
    }

    // Delete asks first: it can't be undone.
    Dialog {
        id: deleteDialog
        objectName: "webhookDelete"
        property string name: ""
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: 400
        modal: true
        title: qsTr("Delete Webhook?")
        background: Rectangle { color: theme.background; border.color: theme.colors.selection; radius: theme.radius }
        contentItem: ColumnLayout {
            spacing: 12
            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: qsTr("This will permanently remove %1. This cannot be undone.").arg(deleteDialog.name)
            }
            RowLayout {
                Layout.alignment: Qt.AlignRight
                Button { flat: true; font.capitalization: Font.MixedCase; text: qsTr("Cancel"); onClicked: deleteDialog.close() }
                Button {
                    objectName: "webhookDeleteYes"
                    font.capitalization: Font.MixedCase
                    text: qsTr("Delete")
                    onClicked: {
                        deleteDialog.close()
                        page.hooks.remove(deleteDialog.name)
                    }
                }
            }
        }
    }

    Dialog {
        id: newDialog
        objectName: "webhookNew"
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: 460
        modal: true
        title: qsTr("New Webhook")
        background: Rectangle { color: theme.background; border.color: theme.colors.selection; radius: theme.radius }
        function ask() {
            hookName.text = ""
            hookDescription.text = ""
            hookEvents.text = ""
            hookSkills.text = ""
            hookDeliver.currentIndex = 0
            hookChat.text = ""
            hookPayload.checked = false
            hookPrompt.text = ""
            open()
        }
        Connections {
            target: page.hooks
            function onCreatedChanged() {
                if (newDialog.visible && page.hooks.createdSecret.length > 0) {
                    newDialog.close()
                    createdDialog.open()
                }
            }
        }
        contentItem: ColumnLayout {
            spacing: 8
            Field { id: hookName; name: "webhookName"; label: qsTr("Name"); placeholder: qsTr("e.g. github-push") }
            Field { id: hookDescription; name: "webhookDescription"; label: qsTr("Description"); placeholder: qsTr("What this webhook does (optional)") }
            Field { id: hookEvents; name: "webhookEvents"; label: qsTr("Events"); placeholder: qsTr("comma-separated, leave empty for all") }
            Field { id: hookSkills; name: "webhookSkills"; label: qsTr("Skills"); placeholder: qsTr("comma-separated skill names (optional)") }
            Label { text: qsTr("Deliver To") }
            ComboBox {
                id: hookDeliver
                objectName: "webhookDeliver"
                Layout.fillWidth: true
                readonly property var keys: ["log", "telegram", "discord", "slack", "email", "github_comment"]
                model: keys.map(k => page.hooks.deliverLabel(k))
            }
            Field {
                id: hookChat
                name: "webhookChat"
                visible: page.hooks.needsChat(hookDeliver.keys[hookDeliver.currentIndex])
                label: qsTr("Chat ID")
            }
            Switch { id: hookPayload; objectName: "webhookPayloadOnly"; text: qsTr("Deliver Payload Only") }
            Label { text: qsTr("Prompt") }
            TextArea {
                id: hookPrompt
                objectName: "webhookPrompt"
                Layout.fillWidth: true
                Layout.preferredHeight: 70
                wrapMode: TextEdit.Wrap
                placeholderText: qsTr("Instructions for the agent when this webhook fires (optional)")
            }
            Label {
                objectName: "webhookCreateError"
                visible: text.length > 0
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: theme.colors.red
                text: page.hooks.createError
            }
            RowLayout {
                Layout.alignment: Qt.AlignRight
                Button { flat: true; font.capitalization: Font.MixedCase; text: qsTr("Cancel"); onClicked: newDialog.close() }
                Button {
                    objectName: "webhookCreate"
                    font.capitalization: Font.MixedCase
                    text: page.hooks.creating ? qsTr("Creating…") : qsTr("Create")
                    enabled: hookName.text.trim().length > 0 && !page.hooks.creating
                    onClicked: page.hooks.create(hookName.text, hookDescription.text, hookEvents.text, hookSkills.text,
                                                 hookDeliver.keys[hookDeliver.currentIndex], hookChat.text, hookPayload.checked,
                                                 hookPrompt.text)
                }
            }
        }
    }

    // The secret, once: this doesn't close by a stray click or Esc.
    Dialog {
        id: createdDialog
        objectName: "webhookCreated"
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: 460
        modal: true
        closePolicy: Popup.NoAutoClose
        title: qsTr("Webhook Created")
        background: Rectangle { color: theme.background; border.color: theme.colors.selection; radius: theme.radius }
        contentItem: ColumnLayout {
            spacing: 8
            Label { Layout.fillWidth: true; wrapMode: Text.Wrap; text: qsTr("Copy the secret now. It is only shown once.") }
            Label { text: qsTr("Webhook URL"); font.bold: true }
            RowLayout {
                Layout.fillWidth: true
                Label { Layout.fillWidth: true; text: page.hooks.createdUrl; wrapMode: Text.WrapAnywhere }
                Button { flat: true; font.capitalization: Font.MixedCase; text: qsTr("Copy"); onClicked: page.hooks.copy(page.hooks.createdUrl) }
            }
            Label { text: qsTr("Secret"); font.bold: true }
            RowLayout {
                Layout.fillWidth: true
                Label { objectName: "webhookSecret"; Layout.fillWidth: true; text: page.hooks.createdSecret; font.family: "monospace"; wrapMode: Text.WrapAnywhere }
                Button {
                    objectName: "webhookCopySecret"
                    flat: true
                    font.capitalization: Font.MixedCase
                    text: qsTr("Copy")
                    onClicked: page.hooks.copy(page.hooks.createdSecret)
                }
            }
            Button {
                objectName: "webhookDone"
                Layout.alignment: Qt.AlignRight
                font.capitalization: Font.MixedCase
                text: qsTr("Done")
                onClicked: {
                    createdDialog.close()
                    page.hooks.forgetCreated()
                }
            }
        }
    }

    ScrollView {
        anchors.fill: parent
        contentWidth: availableWidth
        ColumnLayout {
            width: parent.width
            spacing: 4

            RowLayout {
                Layout.fillWidth: true
                Layout.leftMargin: 8
                Layout.rightMargin: 16
                Layout.topMargin: 8
                Button {
                    objectName: "webhooksBack"
                    flat: true
                    font.capitalization: Font.MixedCase
                    text: "‹  " + qsTr("Settings")
                    onClicked: backend.settings.back()
                }
                Item { Layout.fillWidth: true }
                Button {
                    objectName: "webhookNewButton"
                    flat: true
                    font.capitalization: Font.MixedCase
                    text: "+  " + qsTr("New Webhook")
                    enabled: page.hooks.loaded && page.hooks.error.length === 0 && backend.status === "connected"
                    onClicked: newDialog.ask()
                }
            }
            Label {
                visible: page.hooks.error.length > 0
                Layout.leftMargin: 16
                Layout.rightMargin: 16
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: theme.colors.red
                text: page.hooks.error
            }

            // The receiver is off: nothing reaches the bots until it's on.
            Rectangle {
                objectName: "webhooksOff"
                visible: page.hooks.loaded && !page.hooks.receiverOn && page.hooks.error.length === 0
                Layout.fillWidth: true
                Layout.margins: 16
                implicitHeight: offColumn.implicitHeight + 24
                radius: theme.radius
                color: theme.colors.selection
                ColumnLayout {
                    id: offColumn
                    anchors.fill: parent
                    anchors.margins: 12
                    Label { text: qsTr("Webhook Receiver Is Off"); font.bold: true }
                    Label { Layout.fillWidth: true; wrapMode: Text.Wrap; text: qsTr("Turn it on to let other services send events to your bots.") }
                    Button {
                        objectName: "webhooksTurnOn"
                        font.capitalization: Font.MixedCase
                        text: page.hooks.turningOn ? qsTr("Turning On…") : qsTr("Turn On Webhooks")
                        enabled: !page.hooks.turningOn
                        onClicked: page.hooks.turnOn()
                    }
                }
            }
            Label {
                objectName: "webhooksRestart"
                visible: page.hooks.needsRestart
                Layout.leftMargin: 16
                Layout.rightMargin: 16
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: theme.colors.orange
                text: qsTr("Webhooks are enabled, but the gateway still needs a restart before the receiver can come online. Restart it from Status & Maintenance.")
            }

            Label {
                visible: page.hooks.rows.length > 0
                Layout.leftMargin: 16
                Layout.topMargin: 8
                text: qsTr("Subscriptions (%1)").arg(page.hooks.rows.length)
                color: theme.colors.muted
                font.pixelSize: 12
                font.bold: true
            }
            ColumnLayout {
                objectName: "webhooksEmpty"
                visible: page.hooks.loaded && page.hooks.rows.length === 0 && page.hooks.error.length === 0
                Layout.leftMargin: 16
                Layout.topMargin: 8
                Label { text: qsTr("No Webhooks Yet"); font.bold: true }
                Label { text: qsTr("A webhook lets another service start a bot."); color: theme.colors.muted }
            }
            Repeater {
                model: page.hooks.rows
                delegate: RowLayout {
                    required property var modelData
                    required property int index
                    objectName: "webhookRow-" + index
                    Layout.fillWidth: true
                    Layout.leftMargin: 16
                    Layout.rightMargin: 16
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 0
                        Label { text: modelData.name; font.bold: true }
                        Label { objectName: "webhookLine"; text: modelData.line; color: theme.colors.muted }
                        Label {
                            visible: modelData.description.length > 0
                            Layout.fillWidth: true
                            wrapMode: Text.Wrap
                            text: modelData.description
                            color: theme.colors.muted
                            font.pixelSize: 12
                        }
                    }
                    Button {
                        objectName: "webhookCopy-" + index
                        flat: true
                        font.capitalization: Font.MixedCase
                        text: qsTr("Copy URL")
                        enabled: modelData.url.length > 0
                        onClicked: page.hooks.copy(modelData.url)
                    }
                    Button {
                        objectName: "webhookDelete-" + index
                        flat: true
                        font.capitalization: Font.MixedCase
                        text: qsTr("Delete")
                        onClicked: {
                            deleteDialog.name = modelData.name
                            deleteDialog.open()
                        }
                    }
                    Switch {
                        objectName: "webhookSwitch-" + index
                        checked: modelData.on
                        onToggled: {
                            const wanted = checked
                            checked = Qt.binding(() => modelData.on)
                            page.hooks.setOn(modelData.name, wanted)
                        }
                    }
                }
            }
            Label {
                visible: page.hooks.rows.length > 0
                Layout.leftMargin: 16
                Layout.rightMargin: 16
                Layout.topMargin: 8
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: theme.colors.muted
                font.pixelSize: 12
                text: qsTr("Changes take effect right away once the receiver is running. A webhook that is off rejects incoming events.")
            }
            Item { Layout.preferredHeight: 16 }
        }
    }
}
