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
            RowLayout {
                Layout.leftMargin: 8
                Layout.rightMargin: 16
                Button {
                    objectName: "statusDoctor"
                    flat: true
                    font.capitalization: Font.MixedCase
                    text: qsTr("Run Doctor")
                    enabled: !page.status.doctorBusy && backend.status === "connected"
                    onClicked: page.status.runDoctor()
                }
                Label {
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    color: theme.colors.muted
                    text: qsTr("Health-check the install, config, and providers")
                }
            }
            Label {
                objectName: "statusDoctorWords"
                visible: text.length > 0
                Layout.leftMargin: 16
                Layout.rightMargin: 16
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: page.status.doctorWords
                color: page.status.doctorFailed ? theme.colors.red : theme.colors.muted
            }
            TextEdit {
                objectName: "statusDoctorLines"
                visible: page.status.doctorLines.length > 0
                Layout.leftMargin: 16
                Layout.rightMargin: 16
                Layout.fillWidth: true
                text: page.status.doctorLines.join("\n")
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
