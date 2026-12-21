// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Spawn Tree, under Settings (HQ's spec 3x-morepages §16): the subagents your bots have started that are running now,
// grouped by bot and chat, each under the one that started it. Read every 3 seconds while it shows. A row opens its chat.
Item {
    id: page
    objectName: "spawnView"
    readonly property var tree: backend.spawnTree

    ScrollView {
        anchors.fill: parent
        contentWidth: availableWidth
        ColumnLayout {
            width: parent.width
            spacing: 2

            RowLayout {
                Layout.fillWidth: true
                Layout.leftMargin: 8
                Layout.rightMargin: 16
                Layout.topMargin: 8
                Button {
                    objectName: "spawnBack"
                    flat: true
                    font.capitalization: Font.MixedCase
                    text: "‹  " + qsTr("Settings")
                    onClicked: backend.settings.back()
                }
                Item { Layout.fillWidth: true }
                Label {
                    objectName: "spawnHeader"
                    visible: page.tree.loaded && page.tree.rows.length > 0
                    text: page.tree.header
                    color: theme.colors.muted
                }
            }
            Label {
                objectName: "spawnPaused"
                visible: page.tree.paused
                Layout.leftMargin: 16
                Layout.rightMargin: 16
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: theme.colors.orange
                text: qsTr("New subagents are paused on this gateway.")
            }
            Label {
                objectName: "spawnError"
                visible: text.length > 0
                Layout.leftMargin: 16
                Layout.rightMargin: 16
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: theme.colors.red
                text: page.tree.unsupported ? qsTr("This Hermes doesn’t list its running subagents. Update Hermes to see them here.")
                                            : page.tree.error
            }
            ColumnLayout {
                objectName: "spawnEmpty"
                visible: page.tree.loaded && page.tree.rows.length === 0 && !page.tree.unsupported && page.tree.error.length === 0
                Layout.leftMargin: 16
                Layout.rightMargin: 16
                Layout.topMargin: 12
                Label { text: qsTr("No Live Subagents"); font.bold: true }
                Label {
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    color: theme.colors.muted
                    text: qsTr("When a bot hands work to helpers, they show up here while they run.")
                }
            }

            Repeater {
                model: page.tree.rows
                delegate: Loader {
                    required property var modelData
                    required property int index
                    objectName: "spawnRow-" + index
                    Layout.fillWidth: true
                    sourceComponent: modelData.kind === "bot" ? botRow : modelData.kind === "chat" ? chatRow : agentRow
                    property var row: modelData
                }
            }
            Item { Layout.preferredHeight: 16 }
        }
    }

    Component {
        id: botRow
        Label {
            leftPadding: 16
            topPadding: 12
            text: backend.botDetails(row.profile).name || row.profile
            font.bold: true
        }
    }
    Component {
        id: chatRow
        Label {
            leftPadding: 16
            topPadding: 6
            text: row.title
            color: theme.colors.muted
            font.pixelSize: 12
        }
    }
    Component {
        id: agentRow
        ItemDelegate {
            objectName: "spawnAgent"
            leftPadding: 16 + 16 * row.indent
            rightPadding: 16
            onClicked: if (row.session.length > 0) backend.openChat(row.profile, row.session)
            contentItem: ColumnLayout {
                spacing: 2
                Label {
                    Layout.fillWidth: true
                    text: row.goal
                    wrapMode: Text.Wrap
                    maximumLineCount: 2
                    elide: Text.ElideRight
                }
                RowLayout {
                    spacing: 6
                    Rectangle {
                        width: 7
                        height: 7
                        radius: 3.5
                        color: row.failed ? theme.colors.red : row.running ? theme.colors.green : theme.colors.muted
                    }
                    Label {
                        objectName: "spawnAgentDetail"
                        text: row.detail
                        color: theme.colors.muted
                        font.pixelSize: 12
                    }
                }
            }
            Accessible.name: row.goal + ", " + row.status + ", " + row.detail
        }
    }
}
