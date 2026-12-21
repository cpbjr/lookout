// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Messaging, under Settings (HQ's spec 3x-morepages §12): for each bot, the apps it can be messaged through, and for
// each app its switch, its keys, Test Connection, who may message the bot there, and the setup guide.
Item {
    id: page
    objectName: "messagingView"
    readonly property var msg: backend.messaging
    readonly property var detail: msg.detail

    component Heading: Label {
        Layout.leftMargin: 16
        Layout.topMargin: 12
        color: theme.colors.muted
        font.pixelSize: 12
        font.bold: true
    }

    // A key's value, typed once: it goes to the gateway and is never shown again.
    Dialog {
        id: keyDialog
        objectName: "messagingKey"
        property var key: ({})
        function ask(key) {
            keyDialog.key = key
            keyValue.text = ""
            open()
        }
        onOpened: keyValue.forceActiveFocus()
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: 440
        modal: true
        title: key.label || ""
        background: Rectangle { color: theme.background; border.color: theme.colors.selection; radius: theme.radius }
        contentItem: ColumnLayout {
            spacing: 8
            Label {
                visible: text.length > 0
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: theme.colors.muted
                text: keyDialog.key.description || ""
            }
            TextField {
                id: keyValue
                objectName: "messagingKeyValue"
                Layout.fillWidth: true
                echoMode: keyDialog.key.password ? TextInput.Password : TextInput.Normal
                placeholderText: keyDialog.key.set ? qsTr("Type a new value to replace it") : ""
            }
            RowLayout {
                Layout.fillWidth: true
                Button {
                    visible: (keyDialog.key.url || "").length > 0
                    flat: true
                    font.capitalization: Font.MixedCase
                    text: qsTr("Get a Key")
                    onClicked: Qt.openUrlExternally(keyDialog.key.url)
                }
                Button {
                    objectName: "messagingKeyRemove"
                    visible: keyDialog.key.set === true
                    flat: true
                    font.capitalization: Font.MixedCase
                    text: qsTr("Remove")
                    onClicked: {
                        keyDialog.close()
                        page.msg.clearKey(keyDialog.key.key)
                    }
                }
                Item { Layout.fillWidth: true }
                Button { flat: true; font.capitalization: Font.MixedCase; text: qsTr("Cancel"); onClicked: keyDialog.close() }
                Button {
                    objectName: "messagingKeySave"
                    font.capitalization: Font.MixedCase
                    text: qsTr("Save")
                    enabled: keyValue.text.trim().length > 0
                    onClicked: {
                        const value = keyValue.text
                        keyValue.text = ""
                        keyDialog.close()
                        page.msg.saveKey(keyDialog.key.key, value)
                    }
                }
            }
        }
    }

    Dialog {
        id: removeDialog
        objectName: "messagingRemove"
        property string userId: ""
        property string name: ""
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: 400
        modal: true
        title: qsTr("Remove %1?").arg(removeDialog.name)
        background: Rectangle { color: theme.background; border.color: theme.colors.selection; radius: theme.radius }
        contentItem: ColumnLayout {
            spacing: 12
            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: qsTr("They won’t be able to message this bot until you approve them again.")
            }
            RowLayout {
                Layout.alignment: Qt.AlignRight
                Button { flat: true; font.capitalization: Font.MixedCase; text: qsTr("Cancel"); onClicked: removeDialog.close() }
                Button {
                    objectName: "messagingRemoveYes"
                    font.capitalization: Font.MixedCase
                    text: qsTr("Remove")
                    onClicked: {
                        removeDialog.close()
                        page.msg.revoke(removeDialog.userId)
                    }
                }
            }
        }
    }

    // Restarting asks first: bots stop for a moment.
    Dialog {
        id: restartAsk
        objectName: "messagingRestartAsk"
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: 420
        modal: true
        title: qsTr("Restart Gateway?")
        background: Rectangle { color: theme.background; border.color: theme.colors.selection; radius: theme.radius }
        contentItem: ColumnLayout {
            spacing: 12
            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: qsTr("Your bots stop for a moment while the gateway restarts, and Lookout reconnects by itself.")
            }
            RowLayout {
                Layout.alignment: Qt.AlignRight
                Button { flat: true; font.capitalization: Font.MixedCase; text: qsTr("Cancel"); onClicked: restartAsk.close() }
                Button {
                    objectName: "messagingRestartYes"
                    font.capitalization: Font.MixedCase
                    text: qsTr("Restart")
                    onClicked: {
                        restartAsk.close()
                        page.restarting = true
                        backend.gatewayStatus.run("restart")
                    }
                }
            }
        }
    }
    property bool restarting: false
    Connections {
        target: backend.gatewayStatus
        function onActionChanged() {
            const status = backend.gatewayStatus
            if (page.restarting && status.actionKind === "restart" && !status.actionBusy) {
                page.restarting = false
                if (!status.actionFailed)
                    page.msg.restartDone()
            }
        }
    }

    // "Set Up with Telegram": Open Telegram here, or scan the code with Telegram on another device.
    Dialog {
        id: telegramSetup
        objectName: "telegramSetup"
        readonly property var setup: page.msg.telegram
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: 460
        modal: true
        closePolicy: Popup.CloseOnEscape
        title: qsTr("Set Up with Telegram")
        onOpened: setup.start()
        onClosed: setup.close()
        background: Rectangle { color: theme.background; border.color: theme.colors.selection; radius: theme.radius }
        contentItem: ColumnLayout {
            spacing: 12
            readonly property string phase: telegramSetup.setup.phase

            Label {
                visible: parent.phase === "starting" || parent.phase === "applying"
                Layout.fillWidth: true
                horizontalAlignment: Text.AlignHCenter
                color: theme.colors.muted
                text: parent.phase === "applying" ? qsTr("Saving…") : qsTr("Starting…")
            }

            // Waiting.
            Label {
                visible: parent.phase === "waiting"
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                horizontalAlignment: Text.AlignHCenter
                text: telegramSetup.setup.link.length > 0
                      ? qsTr("Press Open Telegram and confirm there. Hermes creates the bot and finds your Telegram user ID for you.")
                      : qsTr("Scan the code with Telegram and confirm there. Hermes creates the bot and finds your Telegram user ID for you.")
            }
            AccentButton {
                objectName: "telegramOpen"
                visible: parent.phase === "waiting" && telegramSetup.setup.link.length > 0
                Layout.fillWidth: true
                text: qsTr("Open Telegram")
                onClicked: Qt.openUrlExternally(telegramSetup.setup.link)
            }
            Rectangle {
                visible: parent.phase === "waiting" && telegramSetup.setup.qr.length > 0
                Layout.alignment: Qt.AlignHCenter
                width: 224
                height: 224
                radius: 12
                color: "white"
                Image {
                    objectName: "telegramQr"
                    anchors.centerIn: parent
                    width: 200
                    height: 200
                    sourceSize: Qt.size(400, 400)
                    smooth: false
                    source: telegramSetup.setup.qr
                }
            }
            Label {
                visible: parent.phase === "waiting" && telegramSetup.setup.qr.length > 0
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                horizontalAlignment: Text.AlignHCenter
                color: theme.colors.muted
                font.pixelSize: 12
                text: qsTr("The QR code is for Telegram on your phone or another device.")
            }
            Label {
                objectName: "telegramWaiting"
                visible: parent.phase === "waiting"
                Layout.fillWidth: true
                horizontalAlignment: Text.AlignHCenter
                color: theme.colors.muted
                text: qsTr("Waiting for Telegram…") + (telegramSetup.setup.remaining.length > 0
                      ? "  " + qsTr("Expires in %1").arg(telegramSetup.setup.remaining) : "")
            }

            // Ready.
            Label {
                objectName: "telegramConnected"
                visible: parent.phase === "ready" || parent.phase === "applied"
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                horizontalAlignment: Text.AlignHCenter
                font.bold: true
                font.pixelSize: 18
                color: theme.colors.green
                text: telegramSetup.setup.connected
            }
            Label {
                visible: parent.phase === "ready" && telegramSetup.setup.owner.length > 0
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                horizontalAlignment: Text.AlignHCenter
                text: qsTr("Only you (Telegram user %1) can message this bot at first. You can approve more people later.").arg(telegramSetup.setup.owner)
            }
            TextField {
                id: telegramIds
                objectName: "telegramUserId"
                visible: parent.phase === "ready" && telegramSetup.setup.owner.length === 0
                Layout.fillWidth: true
                placeholderText: qsTr("Telegram User ID")
            }
            Label {
                visible: telegramIds.visible
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: theme.colors.muted
                font.pixelSize: 12
                text: qsTr("Telegram didn’t say who you are. Type your numeric Telegram user ID (the bot @userinfobot tells you), so only you can message this bot.")
            }

            // Expired, or it couldn't start.
            Label {
                objectName: "telegramExpired"
                visible: parent.phase === "expired" || parent.phase === "failed"
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                horizontalAlignment: Text.AlignHCenter
                text: parent.phase === "expired" ? qsTr("This link expired. Start again.")
                                                 : qsTr("Couldn’t Start Telegram Setup") + ": " + telegramSetup.setup.notice
            }
            Label {
                objectName: "telegramNotice"
                visible: telegramSetup.setup.notice.length > 0 && parent.phase !== "failed"
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                horizontalAlignment: Text.AlignHCenter
                color: parent.phase === "waiting" ? theme.colors.orange : theme.colors.red
                font.pixelSize: 12
                text: telegramSetup.setup.notice
            }

            RowLayout {
                Layout.fillWidth: true
                Item { Layout.fillWidth: true }
                Button {
                    flat: true
                    font.capitalization: Font.MixedCase
                    text: parent.parent.phase === "applied" ? qsTr("Done") : qsTr("Cancel")
                    enabled: parent.parent.phase !== "applying"
                    onClicked: telegramSetup.close()
                }
                Button {
                    objectName: "telegramAgain"
                    visible: parent.parent.phase === "expired" || parent.parent.phase === "failed"
                    font.capitalization: Font.MixedCase
                    text: parent.parent.phase === "expired" ? qsTr("Start Again") : qsTr("Try Again")
                    onClicked: telegramSetup.setup.start()
                }
                AccentButton {
                    objectName: "telegramFinish"
                    visible: parent.parent.phase === "ready"
                    text: qsTr("Finish")
                    enabled: telegramSetup.setup.owner.length > 0 || telegramIds.text.trim().length > 0
                    onClicked: telegramSetup.setup.finish(telegramIds.text)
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
                    objectName: "messagingBack"
                    flat: true
                    font.capitalization: Font.MixedCase
                    text: "‹  " + (page.msg.selected.length > 0 ? qsTr("Messaging") : qsTr("Settings"))
                    onClicked: page.msg.selected.length > 0 ? page.msg.back() : backend.settings.back()
                }
                Item { Layout.fillWidth: true }
                Label { visible: botPicker.visible; text: qsTr("Bot"); color: theme.colors.muted }
                ComboBox {
                    id: botPicker
                    objectName: "messagingBot"
                    visible: backend.bots.count > 1 && page.msg.selected.length === 0
                    model: backend.bots
                    textRole: "name"
                    valueRole: "profile"
                    Component.onCompleted: currentIndex = Math.max(0, indexOfValue(page.msg.profile))
                    onActivated: page.msg.load(currentValue)
                }
            }

            Label {
                objectName: "messagingError"
                visible: page.msg.error.length > 0
                Layout.leftMargin: 16
                Layout.rightMargin: 16
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: theme.colors.red
                text: qsTr("Can’t Load Messaging") + ": " + page.msg.error
            }
            RowLayout {
                objectName: "messagingRestart"
                visible: page.msg.needsRestart
                Layout.leftMargin: 16
                Layout.rightMargin: 16
                Layout.fillWidth: true
                Label {
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    color: backend.gatewayStatus.actionFailed && backend.gatewayStatus.actionKind === "restart" ? theme.colors.red : theme.colors.orange
                    text: page.restarting ? qsTr("Restarting…")
                        : backend.gatewayStatus.actionFailed && backend.gatewayStatus.actionKind === "restart" ? backend.gatewayStatus.actionWords
                        : qsTr("Restart your gateway to use this change.")
                }
                Button {
                    objectName: "messagingRestartGateway"
                    flat: true
                    font.capitalization: Font.MixedCase
                    text: qsTr("Restart Gateway")
                    enabled: !page.restarting && !backend.gatewayStatus.actionBusy && backend.status === "connected"
                    onClicked: restartAsk.open()
                }
            }

            // The list.
            ColumnLayout {
                visible: page.msg.selected.length === 0
                Layout.fillWidth: true
                spacing: 2
                ColumnLayout {
                    objectName: "messagingEmpty"
                    visible: page.msg.loaded && page.msg.platforms.length === 0 && page.msg.error.length === 0
                    Layout.leftMargin: 16
                    Layout.topMargin: 8
                    Label { text: qsTr("No Messaging Apps"); font.bold: true }
                    Label { text: qsTr("This gateway has no messaging apps to set up."); color: theme.colors.muted }
                }
                Repeater {
                    model: page.msg.platforms
                    delegate: ItemDelegate {
                        required property var modelData
                        required property int index
                        objectName: "messagingPlatform-" + index
                        Layout.fillWidth: true
                        leftPadding: 16
                        rightPadding: 16
                        onClicked: page.msg.open(modelData.id)
                        contentItem: RowLayout {
                            Label { text: modelData.name; Layout.preferredWidth: 180; font.bold: true }
                            Rectangle {
                                width: 8
                                height: 8
                                radius: 4
                                color: modelData.statusKind === "ok" ? theme.colors.green
                                     : modelData.statusKind === "error" ? theme.colors.red : theme.colors.muted
                            }
                            Label {
                                objectName: "messagingStatus"
                                Layout.fillWidth: true
                                elide: Text.ElideRight
                                text: modelData.status
                                color: modelData.statusKind === "error" ? theme.colors.red : theme.colors.muted
                            }
                            Label { text: "›"; color: theme.colors.muted }
                        }
                    }
                }
            }

            // One app.
            ColumnLayout {
                objectName: "messagingDetail"
                visible: page.msg.selected.length > 0 && page.detail.id !== undefined
                Layout.fillWidth: true
                spacing: 4
                RowLayout {
                    Layout.leftMargin: 16
                    Layout.rightMargin: 16
                    Layout.fillWidth: true
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 0
                        Label { text: page.detail.name || ""; font.bold: true; font.pixelSize: 18 }
                        Label {
                            text: page.detail.status || ""
                            color: page.detail.statusKind === "error" ? theme.colors.red : theme.colors.muted
                        }
                    }
                    Switch {
                        objectName: "messagingOn"
                        text: qsTr("On")
                        checked: page.detail.enabled === true
                        onToggled: {
                            const wanted = checked
                            checked = Qt.binding(() => page.detail.enabled === true)
                            page.msg.setEnabled(wanted)
                        }
                    }
                }
                Label {
                    visible: (page.detail.description || "").length > 0
                    Layout.leftMargin: 16
                    Layout.rightMargin: 16
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    color: theme.colors.muted
                    text: page.detail.description || ""
                }

                AccentButton {
                    objectName: "telegramSetUp"
                    visible: page.detail.id === "telegram" && page.detail.configured !== true
                    Layout.leftMargin: 16
                    Layout.topMargin: 8
                    text: qsTr("Set Up with Telegram")
                    onClicked: telegramSetup.open()
                }

                Heading { text: qsTr("Keys") }
                Repeater {
                    model: (page.detail.keys || []).filter(k => !k.advanced || advancedKeys.checked)
                    delegate: ItemDelegate {
                        required property var modelData
                        required property int index
                        objectName: "messagingKeyRow-" + index
                        Layout.fillWidth: true
                        leftPadding: 16
                        rightPadding: 16
                        onClicked: keyDialog.ask(modelData)
                        contentItem: ColumnLayout {
                            spacing: 0
                            RowLayout {
                                Label { text: modelData.label; Layout.fillWidth: true }
                                Label {
                                    objectName: "messagingKeyState"
                                    text: modelData.set ? (modelData.shown.length > 0 ? qsTr("Set") + " · " + modelData.shown : qsTr("Set")) : qsTr("Not Set")
                                    color: modelData.set ? theme.colors.muted : theme.colors.orange
                                }
                            }
                            Label {
                                visible: modelData.description.length > 0
                                Layout.fillWidth: true
                                wrapMode: Text.Wrap
                                text: modelData.description
                                color: theme.colors.muted
                                font.pixelSize: 12
                            }
                        }
                    }
                }
                CheckBox {
                    id: advancedKeys
                    objectName: "messagingAdvanced"
                    Layout.leftMargin: 12
                    visible: (page.detail.keys || []).some(k => k.advanced)
                    text: qsTr("Advanced")
                }

                RowLayout {
                    Layout.leftMargin: 8
                    Layout.rightMargin: 16
                    Button {
                        objectName: "messagingTest"
                        flat: true
                        font.capitalization: Font.MixedCase
                        text: page.msg.testing ? qsTr("Testing…") : qsTr("Test Connection")
                        enabled: !page.msg.testing && backend.status === "connected"
                        onClicked: page.msg.test()
                    }
                    Label {
                        objectName: "messagingTestWords"
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        text: page.msg.testWords
                        color: page.msg.testOk ? theme.colors.green : theme.colors.red
                    }
                }

                Heading { text: qsTr("Who Can Message This Bot") }
                Label {
                    visible: (page.detail.pending || []).length === 0 && (page.detail.approved || []).length === 0
                    Layout.leftMargin: 16
                    text: qsTr("Nobody has asked yet.")
                    color: theme.colors.muted
                }
                Repeater {
                    model: page.detail.pending || []
                    delegate: RowLayout {
                        required property var modelData
                        required property int index
                        Layout.fillWidth: true
                        Layout.leftMargin: 16
                        Layout.rightMargin: 16
                        Label { text: modelData.name; Layout.fillWidth: true }
                        Label { text: qsTr("Waiting") + (modelData.age.length > 0 ? " · " + modelData.age : ""); color: theme.colors.orange }
                        Button {
                            objectName: "messagingApprove-" + index
                            flat: true
                            font.capitalization: Font.MixedCase
                            text: qsTr("Approve")
                            onClicked: page.msg.approve(modelData.requestId)
                        }
                    }
                }
                Repeater {
                    model: page.detail.approved || []
                    delegate: RowLayout {
                        required property var modelData
                        required property int index
                        objectName: "messagingApproved-" + index
                        Layout.fillWidth: true
                        Layout.leftMargin: 16
                        Layout.rightMargin: 16
                        Label { text: modelData.name; Layout.fillWidth: true }
                        Label { text: qsTr("Approved"); color: theme.colors.muted }
                        Button {
                            objectName: "messagingRevoke-" + index
                            flat: true
                            font.capitalization: Font.MixedCase
                            text: qsTr("Remove")
                            onClicked: {
                                removeDialog.userId = modelData.userId
                                removeDialog.name = modelData.name
                                removeDialog.open()
                            }
                        }
                    }
                }

                Button {
                    visible: (page.detail.docsUrl || "").startsWith("https://")
                    Layout.leftMargin: 8
                    Layout.topMargin: 8
                    flat: true
                    font.capitalization: Font.MixedCase
                    text: qsTr("Setup Guide") + "  ↗"
                    onClicked: Qt.openUrlExternally(page.detail.docsUrl)
                }
            }
            Item { Layout.preferredHeight: 16 }
        }
    }
}
