// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

ApplicationWindow {
    id: win
    width: 960
    height: 680
    minimumWidth: 520
    minimumHeight: 420
    visible: true
    title: "Lookout"
    color: theme.background

    Material.theme: theme.light ? Material.Light : Material.Dark
    Material.accent: theme.accent
    Material.background: theme.background
    Material.foreground: theme.foreground

    readonly property bool rightToLeft: Qt.application.layoutDirection === Qt.RightToLeft
    readonly property bool connected: backend.status === "connected"

    function statusText() {
        switch (backend.status) {
        case "no-gateway": return qsTr("No gateway yet. Add one with lookout add-gateway in a terminal.")
        case "no-password": return qsTr("Your keyring has no password for %1.").arg(backend.gatewayName)
        case "signing-in": return qsTr("Signing in to %1").arg(backend.gatewayName)
        case "connecting": return qsTr("Connecting to %1").arg(backend.gatewayName)
        case "connected": return qsTr("Connected to %1").arg(backend.gatewayName)
        case "sign-in-failed": return qsTr("%1 refused the username or password.").arg(backend.gatewayName)
        default: return qsTr("Can't reach %1. Trying again.").arg(backend.gatewayName)
        }
    }

    function sendComposer() {
        if (backend.send(composer.text))
            composer.clear()
    }

    Shortcut { sequence: "Ctrl+/"; onActivated: help.opened ? help.close() : help.open() }
    Shortcut { sequence: "Ctrl+W"; onActivated: win.close() }
    Shortcut { sequence: "Ctrl+L"; onActivated: composer.forceActiveFocus() }
    Shortcut {
        sequence: "Ctrl+G"
        enabled: backend.gateways.length > 1
        onActivated: gatewayMenu.opened ? gatewayMenu.close() : gatewayMenu.open()
    }

    Item {
        anchors.fill: parent
        LayoutMirroring.enabled: win.rightToLeft
        LayoutMirroring.childrenInherit: true

        ColumnLayout {
            anchors.fill: parent
            anchors.margins: 16
            spacing: 12

            RowLayout {
                Layout.fillWidth: true
                spacing: 12

                Label {
                    objectName: "botName"
                    text: backend.botName.length > 0 ? backend.botName : "Lookout"
                    font.pixelSize: 20
                    font.bold: true
                }
                Rectangle {
                    width: 10
                    height: 10
                    radius: 5
                    color: win.connected ? theme.colors.green
                         : backend.status === "sign-in-failed" || backend.status === "no-password" ? theme.colors.red
                         : theme.colors.muted
                }
                Label {
                    objectName: "status"
                    Layout.fillWidth: true
                    text: win.statusText()
                    color: theme.colors.muted
                    elide: Text.ElideRight
                }
                // With more than one gateway saved, the one in use opens a menu of the others.
                Button {
                    id: gatewaySwitcher
                    objectName: "gatewaySwitcher"
                    visible: backend.gateways.length > 1
                    text: backend.gatewayName + "  ▾"
                    font.capitalization: Font.MixedCase
                    flat: true
                    onClicked: gatewayMenu.open()

                    Menu {
                        id: gatewayMenu
                        objectName: "gatewayMenu"
                        x: gatewaySwitcher.width - width
                        y: gatewaySwitcher.height
                        background: Rectangle {
                            implicitWidth: 200
                            color: theme.background
                            border.color: theme.colors.selection
                            radius: theme.radius
                        }

                        Instantiator {
                            model: backend.gateways
                            delegate: MenuItem {
                                required property string modelData
                                objectName: "gateway-" + modelData
                                text: modelData
                                checkable: true
                                checked: modelData === backend.gatewayName
                                onTriggered: backend.use(modelData)
                            }
                            onObjectAdded: (index, object) => gatewayMenu.insertItem(index, object)
                            onObjectRemoved: (index, object) => gatewayMenu.removeItem(object)
                        }
                    }
                }
                Button {
                    objectName: "retryButton"
                    visible: backend.status === "sign-in-failed" || backend.status === "unreachable" || backend.status === "no-password"
                    text: qsTr("Try again")
                    flat: true
                    onClicked: backend.reconnect()
                }
            }

            // What waits on you comes first.
            Repeater {
                objectName: "approvals"
                model: backend.approvals
                delegate: Rectangle {
                    id: card
                    required property int number
                    required property string command
                    required property string description
                    objectName: "approval-" + number
                    Layout.fillWidth: true
                    implicitHeight: cardColumn.implicitHeight + 24
                    radius: theme.radius
                    color: theme.colors.selection
                    border.color: theme.accent

                    ColumnLayout {
                        id: cardColumn
                        anchors.fill: parent
                        anchors.margins: 12
                        spacing: 8

                        Label {
                            text: description.length > 0
                                  ? qsTr("Approval %1: %2").arg(number).arg(description)
                                  : qsTr("Approval %1").arg(number)
                            font.bold: true
                        }
                        Label {
                            Layout.fillWidth: true
                            text: command
                            font.family: "monospace"
                            wrapMode: Text.WrapAnywhere
                            textFormat: Text.PlainText
                        }
                        RowLayout {
                            spacing: 8
                            Button {
                                id: approveButton
                                objectName: "approve-" + card.number
                                text: qsTr("Approve once")
                                highlighted: true
                                enabled: win.connected
                                onClicked: backend.approve(card.number)
                                // Drawn here, so it reads the same on every Qt and theme.
                                background: Rectangle {
                                    implicitWidth: 96
                                    implicitHeight: 36
                                    radius: theme.radius
                                    color: approveButton.down ? Qt.darker(theme.accent, 1.2)
                                         : approveButton.hovered ? Qt.lighter(theme.accent, 1.1) : theme.accent
                                    opacity: approveButton.enabled ? 1 : 0.4
                                }
                                contentItem: Label {
                                    text: approveButton.text
                                    font: approveButton.font
                                    color: theme.accentForeground
                                    horizontalAlignment: Text.AlignHCenter
                                    verticalAlignment: Text.AlignVCenter
                                }
                            }
                            Button {
                                id: denyButton
                                objectName: "deny-" + card.number
                                text: qsTr("Deny")
                                font.capitalization: Font.MixedCase
                                enabled: win.connected
                                onClicked: backend.deny(card.number)
                                background: Rectangle {
                                    implicitWidth: 96
                                    implicitHeight: 36
                                    radius: theme.radius
                                    color: denyButton.down || denyButton.hovered ? theme.background : "transparent"
                                    border.color: theme.colors.muted
                                    opacity: denyButton.enabled ? 1 : 0.4
                                }
                            }
                        }
                    }
                }
            }

            ListView {
                id: chat
                objectName: "chat"
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                spacing: 10
                model: backend.messages
                onCountChanged: Qt.callLater(positionViewAtEnd)

                delegate: Item {
                    id: row
                    required property string kind
                    required property string text
                    required property string markdown
                    required property bool streaming
                    width: chat.width
                    implicitHeight: bubble.height

                    Rectangle {
                        id: bubble
                        readonly property bool mine: row.kind === "user"
                        readonly property bool notice: row.kind === "notice"
                        anchors.right: mine ? parent.right : undefined
                        anchors.left: mine || notice ? undefined : parent.left
                        anchors.horizontalCenter: notice ? parent.horizontalCenter : undefined
                        width: Math.min(body.implicitWidth + 24, row.width * 0.8)
                        height: body.implicitHeight + 16
                        radius: theme.radius
                        color: mine ? theme.colors.selection : "transparent"
                        border.color: row.kind === "error" ? theme.colors.red : "transparent"

                        // Selectable, so a reply can be copied out (O2).
                        TextEdit {
                            id: body
                            anchors.fill: parent
                            anchors.margins: 8
                            anchors.leftMargin: 12
                            anchors.rightMargin: 12
                            // Replies are Markdown, drawn by Qt's GitHub-flavoured renderer; what you typed stays as typed.
                            readonly property bool rich: row.kind === "assistant" && row.text.length > 0
                            text: rich ? row.markdown : (row.text.length > 0 ? row.text : (row.streaming ? "…" : ""))
                            textFormat: rich ? TextEdit.MarkdownText : TextEdit.PlainText
                            wrapMode: TextEdit.Wrap
                            readOnly: true
                            selectByMouse: true
                            selectByKeyboard: true
                            color: row.kind === "error" ? theme.colors.red
                                 : bubble.notice ? theme.colors.muted : theme.foreground
                            horizontalAlignment: bubble.notice ? TextEdit.AlignHCenter : TextEdit.AlignLeft
                            // Links in a reply open in your browser; nothing else is followed.
                            onTextChanged: if (rich) Qt.callLater(() => theme.styleReply(body.textDocument))
                            Component.onCompleted: if (rich) theme.styleReply(body.textDocument)
                            Connections {
                                target: theme
                                function onChanged() { if (body.rich) theme.styleReply(body.textDocument) }
                            }
                            onLinkActivated: link => {
                                if (/^https?:\/\//i.test(link))
                                    Qt.openUrlExternally(link)
                            }
                            HoverHandler {
                                enabled: body.hoveredLink.length > 0
                                cursorShape: Qt.PointingHandCursor
                            }
                            selectionColor: theme.accent
                            selectedTextColor: theme.accentForeground
                            font: win.font
                        }
                    }
                }

                Label {
                    objectName: "empty"
                    anchors.centerIn: parent
                    width: parent.width * 0.7
                    visible: chat.count === 0
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.Wrap
                    color: theme.colors.muted
                    text: win.connected ? qsTr("Say something to %1.").arg(backend.botName)
                                        : win.statusText()
                }
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 8

                TextField {
                    id: composer
                    objectName: "composer"
                    Layout.fillWidth: true
                    placeholderText: backend.busy ? qsTr("%1 is replying").arg(backend.botName) : qsTr("Message")
                    enabled: backend.ready
                    focus: true
                    onAccepted: win.sendComposer()
                }
                Button {
                    id: sendButton
                    objectName: "sendButton"
                    // One button either way: Stop while a reply runs, Send once it is done.
                    text: backend.busy ? qsTr("Stop") : qsTr("Send")
                    highlighted: true
                    enabled: backend.busy ? backend.ready : backend.ready && composer.text.trim().length > 0
                    focusPolicy: Qt.NoFocus
                    onClicked: backend.busy ? backend.stop() : win.sendComposer()
                    background: Rectangle {
                        implicitWidth: 80
                        implicitHeight: 36
                        radius: theme.radius
                        color: !sendButton.enabled ? theme.colors.selection
                             : sendButton.down ? Qt.darker(theme.accent, 1.2)
                             : sendButton.hovered ? Qt.lighter(theme.accent, 1.1) : theme.accent
                    }
                    contentItem: Label {
                        text: sendButton.text
                        font: sendButton.font
                        color: sendButton.enabled ? theme.accentForeground : theme.colors.muted
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                    }
                }
            }
        }
    }

    Popup {
        id: help
        objectName: "help"
        anchors.centerIn: Overlay.overlay
        modal: true
        focus: true
        padding: 24
        background: Rectangle {
            color: theme.background
            border.color: theme.colors.selection
            radius: theme.radius
        }

        ColumnLayout {
            spacing: 8
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true

            Repeater {
                model: [
                    { keys: "Enter", action: qsTr("Send the message") },
                    { keys: "Ctrl+L", action: qsTr("Go to the message box") },
                    { keys: "Ctrl+G", action: qsTr("Switch to another gateway") },
                    { keys: "Ctrl+/", action: qsTr("Show or hide the shortcuts") },
                    { keys: "Ctrl+W", action: qsTr("Close the window") }
                ]
                delegate: RowLayout {
                    required property var modelData
                    spacing: 24

                    Label {
                        Layout.preferredWidth: 72
                        text: modelData.keys
                        color: theme.accent
                        font.bold: true
                    }
                    Label { text: modelData.action }
                }
            }
        }
    }
}
