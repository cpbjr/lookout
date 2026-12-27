// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Status & Maintenance, under Settings (HQ's spec 3x-morepages §15): what the gateway's computer reports, its
// messaging platforms, Hermes updates, recent logs with a level filter, and Run Doctor with its output.
Item {
    id: page
    objectName: "statusView"
    readonly property var status: backend.gatewayStatus

    component Heading: Label {
        Layout.leftMargin: 16
        Layout.topMargin: 12
        color: theme.colors.muted
        font.pixelSize: 12
        font.bold: true
    }
    component Line: RowLayout {
        property string label
        property string value
        Layout.fillWidth: true
        Layout.leftMargin: 16
        Layout.rightMargin: 16
        Label { text: label; Layout.preferredWidth: 200; wrapMode: Text.Wrap }
        Label { text: value; Layout.fillWidth: true; wrapMode: Text.Wrap; color: theme.colors.muted }
    }

    // Restart Gateway and Update Hermes ask first: bots stop for a moment.
    Dialog {
        id: confirm
        objectName: "statusConfirm"
        property string kind: ""
        function ask(kind) {
            confirm.kind = kind
            open()
        }
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: 420
        modal: true
        title: kind === "update" ? qsTr("Update Hermes?") : qsTr("Restart Gateway?")
        background: Rectangle {
            color: theme.background
            border.color: theme.colors.selection
            radius: theme.radius
        }
        contentItem: ColumnLayout {
            spacing: 12
            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: confirm.kind === "update"
                      ? qsTr("Hermes restarts when the update finishes. Bots stop for a moment.")
                      : qsTr("Your bots stop for a moment while the gateway restarts, and Lookout reconnects by itself.")
            }
            RowLayout {
                Layout.alignment: Qt.AlignRight
                Button {
                    flat: true
                    font.capitalization: Font.MixedCase
                    text: qsTr("Cancel")
                    onClicked: confirm.close()
                }
                Button {
                    objectName: "statusConfirmYes"
                    font.capitalization: Font.MixedCase
                    text: confirm.kind === "update" ? qsTr("Update") : qsTr("Restart")
                    onClicked: {
                        confirm.close()
                        page.status.run(confirm.kind)
                    }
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

            Button {
                objectName: "statusBack"
                Layout.leftMargin: 8
                Layout.topMargin: 8
                flat: true
                font.capitalization: Font.MixedCase
                text: "‹  " + qsTr("Settings")
                onClicked: backend.settings.back()
            }
            Label {
                objectName: "statusError"
                visible: page.status.error.length > 0
                Layout.leftMargin: 16
                Layout.rightMargin: 16
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: theme.colors.red
                text: page.status.error
            }

            Heading { text: qsTr("System") }
            Line { objectName: "statusVersion"; label: qsTr("Version"); value: page.status.version || "—" }
            Line { objectName: "statusGateway"; label: qsTr("Messaging Gateway"); value: page.status.gatewayWords || "—" }
            Line { objectName: "statusSessions"; label: qsTr("Active Sessions"); value: page.status.sessionsWords || "—" }
            Line { objectName: "statusUpdate"; label: qsTr("Hermes Updates"); value: page.status.updateWords || "—" }
            Repeater {
                model: page.status.platforms
                delegate: ColumnLayout {
                    required property var modelData
                    required property int index
                    objectName: "statusPlatform-" + index
                    Layout.fillWidth: true
                    Layout.leftMargin: 16
                    Layout.rightMargin: 16
                    spacing: 0
                    RowLayout {
                        Label { text: modelData.name; Layout.preferredWidth: 200 }
                        Rectangle {
                            width: 8
                            height: 8
                            radius: 4
                            color: modelData.down ? theme.colors.red : modelData.up ? theme.colors.green : theme.colors.muted
                        }
                        Label { objectName: "statusPlatformWords"; text: modelData.words; color: theme.colors.muted }
                    }
                    Label {
                        visible: modelData.error.length > 0
                        text: modelData.error
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        color: theme.colors.red
                        font.pixelSize: 12
                    }
                }
            }
            // config.yaml's issues, as Hermes found them when it started.
            Heading {
                objectName: "statusConfigHeading"
                visible: page.status.configIssues.length > 0
                text: qsTr("Config Issues") + "  ·  " + page.status.configWords
            }
            Column {
                Layout.fillWidth: true
                Layout.leftMargin: 16
                Layout.rightMargin: 16
                visible: page.status.configIssues.length > 0
                spacing: 6
                Repeater {
                    model: page.status.configIssues
                    delegate: RowLayout {
                        required property var modelData
                        required property int index
                        objectName: "statusConfigIssue-" + index
                        width: parent ? parent.width : 0
                        Label {
                            Layout.alignment: Qt.AlignTop
                            text: modelData.error ? "✕" : "⚠"
                            color: modelData.error ? theme.colors.red : theme.colors.orange
                        }
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 0
                            Label { objectName: "statusConfigMessage"; Layout.fillWidth: true; wrapMode: Text.Wrap; text: modelData.message }
                            Label {
                                objectName: "statusConfigHint"
                                visible: modelData.hint.length > 0
                                Layout.fillWidth: true
                                wrapMode: Text.Wrap
                                font.pixelSize: 12
                                color: theme.colors.muted
                                text: modelData.hint
                            }
                        }
                    }
                }
            }
            Label {
                visible: page.status.configIssues.length > 0
                Layout.leftMargin: 16
                Layout.rightMargin: 16
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                font.pixelSize: 12
                color: theme.colors.muted
                text: qsTr("Hermes read these in config.yaml on your gateway when it started. Fix them there, then restart the gateway.")
            }
            Button {
                objectName: "statusRefresh"
                Layout.leftMargin: 8
                flat: true
                font.capitalization: Font.MixedCase
                text: page.status.loading ? qsTr("Checking…") : qsTr("Check Again")
                enabled: !page.status.loading
                onClicked: page.status.refresh()
            }

            Heading { text: qsTr("Maintenance") }
            Repeater {
                model: [
                    {kind: "restart", title: qsTr("Restart Gateway"), detail: qsTr("Bots stop for a moment while it restarts.")},
                    {kind: "update", title: qsTr("Update Hermes…"), detail: qsTr("On your gateway computer. Hermes restarts when it finishes.")},
                    {kind: "doctor", title: qsTr("Run Doctor"), detail: qsTr("Health-check the install, config, and providers")},
                    {kind: "audit", title: qsTr("Security Audit"), detail: qsTr("Scan config and skills for risky settings")},
                    {kind: "backup", title: qsTr("Create Backup"), detail: qsTr("Zip config, memories, skills, and sessions on your gateway computer")}
                ]
                delegate: RowLayout {
                    required property var modelData
                    Layout.leftMargin: 8
                    Layout.rightMargin: 16
                    Layout.fillWidth: true
                    Button {
                        objectName: "statusAction-" + modelData.kind
                        flat: true
                        font.capitalization: Font.MixedCase
                        text: modelData.title
                        Layout.preferredWidth: 180
                        enabled: !page.status.actionBusy && backend.status === "connected"
                        // Update Hermes opens its sheet, which checks, shows what's new and asks first.
                        onClicked: modelData.kind === "update" ? backend.openUpdate()
                                   : modelData.kind === "restart" ? confirm.ask(modelData.kind) : page.status.run(modelData.kind)
                    }
                    Label {
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        color: theme.colors.muted
                        text: modelData.detail
                    }
                }
            }
            Label {
                objectName: "statusActionWords"
                visible: text.length > 0
                Layout.leftMargin: 16
                Layout.rightMargin: 16
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: page.status.actionWords
                color: page.status.actionFailed ? theme.colors.red : theme.colors.muted
            }
            TextEdit {
                objectName: "statusActionLines"
                visible: page.status.actionLines.length > 0
                Layout.leftMargin: 16
                Layout.rightMargin: 16
                Layout.fillWidth: true
                text: page.status.actionLines.join("\n")
                readOnly: true
                selectByMouse: true
                wrapMode: TextEdit.WrapAnywhere
                color: theme.foreground
                font.family: "monospace"
                font.pixelSize: 12
            }

            Heading { text: qsTr("Recent Logs") }
            RowLayout {
                Layout.leftMargin: 8
                spacing: 4
                Repeater {
                    model: [{key: "all", label: qsTr("All")}, {key: "errors", label: qsTr("Errors")},
                            {key: "warnings", label: qsTr("Warnings")}]
                    delegate: Button {
                        required property var modelData
                        objectName: "statusLogs-" + modelData.key
                        flat: true
                        checkable: true
                        checked: page.status.logLevel === modelData.key
                        font.capitalization: Font.MixedCase
                        text: modelData.label
                        onClicked: page.status.loadLogs(modelData.key)
                    }
                }
            }
            Label {
                objectName: "statusLogsEmpty"
                visible: !page.status.logsLoading && page.status.logs.length === 0
                Layout.leftMargin: 16
                Layout.rightMargin: 16
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: page.status.logsError.length > 0 ? theme.colors.red : theme.colors.muted
                text: page.status.logsError.length > 0 ? page.status.logsError : qsTr("No logs loaded yet.")
            }
            TextEdit {
                objectName: "statusLogsText"
                visible: page.status.logs.length > 0
                Layout.leftMargin: 16
                Layout.rightMargin: 16
                Layout.fillWidth: true
                text: page.status.logs.join("\n")
                readOnly: true
                selectByMouse: true
                wrapMode: TextEdit.WrapAnywhere
                color: theme.foreground
                font.family: "monospace"
                font.pixelSize: 12
            }
            Item { Layout.preferredHeight: 16 }
        }
    }
}
