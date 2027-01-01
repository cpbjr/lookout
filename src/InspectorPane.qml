// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// HQ's inspector (Inspector.tsx) on the right of the chat: the bot's name, then Activity (what it's doing, what's in
// this chat, the bot's places), Library (the chat's files and links), Tool calls (every step, newest first) and
// Sessions (the bot's other chats). Ctrl+I, or the panel button by the chat's title, shows and hides it.
Rectangle {
    id: pane
    objectName: "inspector"
    // A message to show in the chat, by its key; a chat to open.
    signal showMessage(int key)
    signal chatsAsked()
    color: theme.background
    property var details: ({ working: false, activity: "", tools: [], files: [], links: [], chats: [] })
    function refresh() { details = backend.chatDetails() }
    onVisibleChanged: if (visible) refresh()
    Component.onCompleted: refresh()
    Connections {
        target: backend.messages
        enabled: pane.visible
        function onCountChanged() { Qt.callLater(pane.refresh) }
    }
    Connections {
        target: backend
        enabled: pane.visible
        function onChatChanged() { Qt.callLater(pane.refresh) }
        function onBusyChanged() { Qt.callLater(pane.refresh) }
        function onSessionsChanged() { Qt.callLater(pane.refresh) }
    }
    // Steps change inside a reply as it streams; while the bot works, the lists keep up.
    Timer {
        interval: 1000
        repeat: true
        running: pane.visible && backend.busy
        onTriggered: pane.refresh()
    }

    readonly property var tabs: [{ key: "activity", label: qsTr("Activity") }, { key: "library", label: qsTr("Library") },
                                 { key: "tools", label: qsTr("Tool Calls") }, { key: "sessions", label: qsTr("Sessions") }]

    component Heading: Label {
        Layout.fillWidth: true
        Layout.topMargin: 10
        color: theme.colors.muted
        font.pixelSize: 12
        font.bold: true
    }
    component InfoRow: ItemDelegate {
        id: row
        property string iconName: ""
        property string detail: ""
        Layout.fillWidth: true
        topPadding: 6
        bottomPadding: 6
        icon.source: iconName.length > 0 ? theme.icon(iconName, enabled ? theme.foreground : theme.colors.muted) : ""
        icon.width: 16
        icon.height: 16
        ToolTip.visible: hovered && detail.length > 0
        ToolTip.delay: 500
        ToolTip.text: detail
    }
    component Empty: Label {
        Layout.fillWidth: true
        Layout.topMargin: 24
        horizontalAlignment: Text.AlignHCenter
        wrapMode: Text.Wrap
        color: theme.colors.muted
    }

    Rectangle {
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        anchors.left: parent.left
        width: 1
        color: theme.colors.selection
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 12
        anchors.leftMargin: 13
        spacing: 8

        RowLayout {
            Layout.fillWidth: true
            Label {
                objectName: "inspectorTitle"
                Layout.fillWidth: true
                text: backend.botName
                font.pixelSize: 17
                font.bold: true
                elide: Text.ElideRight
            }
            ToolButton {
                objectName: "inspectorClose"
                focusPolicy: Qt.TabFocus
                icon.source: theme.icon("x", theme.colors.muted)
                icon.width: 14
                icon.height: 14
                Accessible.name: qsTr("Close details")
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Close details (Ctrl+I)")
                onClicked: backend.inspectorOpen = false
            }
        }
        // HQ's segment strip.
        RowLayout {
            Layout.fillWidth: true
            spacing: 2
            Repeater {
                model: pane.tabs
                delegate: AbstractButton {
                    id: tabButton
                    required property var modelData
                    readonly property bool chosen: backend.inspectorTab === modelData.key
                    objectName: "inspectorTab-" + modelData.key
                    Layout.fillWidth: true
                    implicitHeight: 28
                    focusPolicy: Qt.TabFocus
                    Accessible.role: Accessible.PageTab
                    Accessible.name: modelData.label
                    onClicked: backend.inspectorTab = modelData.key
                    background: Rectangle {
                        radius: 7
                        color: tabButton.chosen ? theme.colors.selection : "transparent"
                    }
                    contentItem: Label {
                        text: tabButton.modelData.label
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                        elide: Text.ElideRight
                        font.pixelSize: 12
                        font.bold: tabButton.chosen
                        color: tabButton.chosen ? theme.foreground : theme.colors.muted
                    }
                }
            }
        }

        ScrollView {
            id: scroll
            Layout.fillWidth: true
            Layout.fillHeight: true
            contentWidth: availableWidth
            clip: true

            ColumnLayout {
                width: scroll.availableWidth
                spacing: 2

                // Activity.
                ColumnLayout {
                    objectName: "inspectorActivity"
                    visible: backend.inspectorTab === "activity"
                    Layout.fillWidth: true
                    spacing: 2
                    Heading {
                        visible: pane.details.working
                        text: qsTr("In Progress")
                    }
                    InfoRow {
                        objectName: "inspectorWorking"
                        visible: pane.details.working
                        iconName: "activity"
                        text: backend.approvals.count > 0 ? qsTr("Waiting for your answer")
                            : pane.details.activity.length > 0 ? pane.details.activity : qsTr("Thinking…")
                    }
                    Heading {
                        visible: pane.details.tools.length > 0 || pane.details.files.length > 0 || pane.details.links.length > 0
                        text: qsTr("In This Chat")
                    }
                    InfoRow {
                        objectName: "inspectorSteps"
                        visible: pane.details.tools.length > 0
                        iconName: "wrench"
                        text: qsTr("Steps") + "  ·  " + pane.details.tools.length
                        onClicked: backend.inspectorTab = "tools"
                    }
                    InfoRow {
                        objectName: "inspectorFiles"
                        visible: pane.details.files.length > 0 || pane.details.links.length > 0
                        iconName: "folder-open"
                        text: qsTr("Files and Links") + "  ·  " + (pane.details.files.length + pane.details.links.length)
                        onClicked: backend.inspectorTab = "library"
                    }
                    Heading { text: qsTr("Bot") }
                    InfoRow {
                        objectName: "inspectorJobs"
                        iconName: "alarm-clock"
                        text: qsTr("Jobs")
                        enabled: backend.status === "connected"
                        onClicked: backend.jobs.show()
                    }
                    InfoRow {
                        objectName: "inspectorHistory"
                        iconName: "history"
                        text: qsTr("Chat History")
                        onClicked: pane.chatsAsked()
                    }
                    Heading { text: qsTr("Computer") }
                    InfoRow {
                        objectName: "inspectorBrowser"
                        iconName: "globe"
                        text: qsTr("Watch Browser")
                        enabled: backend.status === "connected"
                        onClicked: backend.watchBrowser(backend.botProfile)
                    }
                    InfoRow {
                        objectName: "inspectorScreen"
                        iconName: "monitor"
                        text: qsTr("Bot Screen")
                        enabled: backend.status === "connected"
                        onClicked: backend.openScreen(backend.botProfile)
                    }
                    InfoRow {
                        objectName: "inspectorTerminal"
                        iconName: "square-terminal"
                        text: qsTr("Terminal")
                        enabled: backend.status === "connected"
                        onClicked: backend.openTerminal(backend.botProfile)
                    }
                }

                // Library: files and links, newest first; each shows where it was said.
                ColumnLayout {
                    objectName: "inspectorLibrary"
                    visible: backend.inspectorTab === "library"
                    Layout.fillWidth: true
                    spacing: 2
                    Heading {
                        visible: pane.details.files.length > 0
                        text: qsTr("Files")
                    }
                    Repeater {
                        model: pane.details.files
                        delegate: InfoRow {
                            required property var modelData
                            required property int index
                            objectName: "inspectorFile-" + index
                            iconName: "file"
                            text: modelData.name
                            detail: modelData.path
                            onClicked: pane.showMessage(modelData.key)
                        }
                    }
                    Heading {
                        visible: pane.details.links.length > 0
                        text: qsTr("Links")
                    }
                    Repeater {
                        model: pane.details.links
                        delegate: InfoRow {
                            required property var modelData
                            required property int index
                            objectName: "inspectorLink-" + index
                            iconName: "link"
                            text: modelData.host
                            detail: modelData.url
                            onClicked: pane.showMessage(modelData.key)
                        }
                    }
                    Empty {
                        objectName: "inspectorLibraryEmpty"
                        visible: pane.details.files.length === 0 && pane.details.links.length === 0
                        text: qsTr("Files and links from this chat show here.")
                    }
                }

                // Tool calls: every step of the chat, newest first.
                ColumnLayout {
                    objectName: "inspectorTools"
                    visible: backend.inspectorTab === "tools"
                    Layout.fillWidth: true
                    spacing: 2
                    Heading {
                        visible: pane.details.tools.length > 0
                        text: qsTr("Steps") + "  ·  " + pane.details.tools.length
                    }
                    Repeater {
                        model: pane.details.tools
                        delegate: InfoRow {
                            required property var modelData
                            required property int index
                            objectName: "inspectorTool-" + index
                            iconName: "wrench"
                            text: modelData.title + (modelData.running ? "  ·  " + qsTr("Running") : modelData.failed ? "  ·  " + qsTr("Failed") : "")
                            onClicked: pane.showMessage(modelData.key)
                        }
                    }
                    Empty {
                        objectName: "inspectorToolsEmpty"
                        visible: pane.details.tools.length === 0
                        text: qsTr("Tool calls from this chat show here.")
                    }
                }

                // Sessions: the bot's other chats, newest first.
                ColumnLayout {
                    objectName: "inspectorSessions"
                    visible: backend.inspectorTab === "sessions"
                    Layout.fillWidth: true
                    spacing: 2
                    InfoRow {
                        objectName: "inspectorNewChat"
                        iconName: "plus"
                        text: qsTr("New chat")
                        enabled: backend.status === "connected"
                        onClicked: backend.newChat()
                    }
                    Repeater {
                        model: pane.details.chats
                        delegate: InfoRow {
                            required property var modelData
                            required property int index
                            objectName: "inspectorChat-" + index
                            iconName: modelData.pinned ? "pin" : "message-circle"
                            text: modelData.title
                            font.bold: modelData.unread
                            onClicked: backend.openChat(backend.botProfile, modelData.id)
                        }
                    }
                    Empty {
                        objectName: "inspectorSessionsEmpty"
                        visible: pane.details.chats.length === 0
                        text: qsTr("No other chats with this bot.")
                    }
                }
            }
        }
    }
}
