// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Diagnostics, under Settings (HQ's spec 3x-diagnostics §2 to §4): the app, the gateway and its recent reconnects,
// startup times, recent errors with those from before the last launch, and Copy Diagnostics for a bug report.
Item {
    id: page
    objectName: "diagnosticsView"

    ScrollView {
        anchors.fill: parent
        contentWidth: availableWidth
        ColumnLayout {
            width: parent.width
            spacing: 4

            Button {
                objectName: "diagnosticsBack"
                Layout.leftMargin: 8
                Layout.topMargin: 8
                flat: true
                font.capitalization: Font.MixedCase
                text: "‹  " + qsTr("Settings")
                onClicked: backend.settings.back()
            }
            Label {
                Layout.leftMargin: 16
                Layout.rightMargin: 16
                Layout.fillWidth: true
                topPadding: 4
                bottomPadding: 8
                wrapMode: Text.Wrap
                color: theme.colors.muted
                text: qsTr("Copy this and send it with a bug report. Passwords, tokens, cookies and web-address details are removed, but error text is included, so read it before you share it.")
            }

            Repeater {
                model: backend.diagnostics.sections
                delegate: ColumnLayout {
                    id: section
                    required property var modelData
                    required property int index
                    objectName: "diagnosticsSection-" + index
                    Layout.fillWidth: true
                    spacing: 2
                    Label {
                        Layout.leftMargin: 16
                        Layout.topMargin: 10
                        text: section.modelData.title
                        color: theme.colors.muted
                        font.pixelSize: 12
                        font.bold: true
                    }
                    Repeater {
                        model: section.modelData.rows
                        delegate: RowLayout {
                            required property var modelData
                            Layout.fillWidth: true
                            Layout.leftMargin: 16
                            Layout.rightMargin: 16
                            Label {
                                text: modelData.label
                                Layout.preferredWidth: 200
                                wrapMode: Text.Wrap
                            }
                            Label {
                                text: modelData.value
                                Layout.fillWidth: true
                                wrapMode: Text.WrapAnywhere
                                color: theme.colors.muted
                            }
                        }
                    }
                    Label {
                        visible: section.modelData.listTitle.length > 0
                        Layout.leftMargin: 16
                        Layout.topMargin: 6
                        text: section.modelData.listTitle
                        color: theme.colors.muted
                        font.pixelSize: 12
                        font.bold: true
                    }
                    Label {
                        visible: section.modelData.listTitle.length > 0 && section.modelData.list.length === 0
                        Layout.leftMargin: 16
                        text: section.modelData.listEmpty
                        color: theme.colors.muted
                    }
                    Repeater {
                        model: section.modelData.list
                        delegate: ColumnLayout {
                            required property var modelData
                            Layout.fillWidth: true
                            Layout.leftMargin: 16
                            Layout.rightMargin: 16
                            spacing: 0
                            Label { text: modelData.value; Layout.fillWidth: true; wrapMode: Text.Wrap }
                            Label { text: modelData.label; color: theme.colors.muted; font.pixelSize: 12 }
                        }
                    }
                }
            }

            Label {
                objectName: "diagnosticsErrorsTitle"
                Layout.leftMargin: 16
                Layout.topMargin: 10
                text: qsTr("Recent errors")
                color: theme.colors.muted
                font.pixelSize: 12
                font.bold: true
            }
            Label {
                objectName: "diagnosticsNoErrors"
                visible: backend.diagnostics.errors.length === 0
                Layout.leftMargin: 16
                text: qsTr("None since launch.")
                color: theme.colors.muted
            }
            Repeater {
                model: backend.diagnostics.errors
                delegate: ColumnLayout {
                    required property var modelData
                    required property int index
                    objectName: "diagnosticsError-" + index
                    Layout.fillWidth: true
                    Layout.leftMargin: 16
                    Layout.rightMargin: 16
                    spacing: 0
                    TextEdit {
                        objectName: "diagnosticsErrorText"
                        Layout.fillWidth: true
                        topPadding: 6
                        text: modelData.message
                        readOnly: true
                        selectByMouse: true
                        wrapMode: TextEdit.WrapAnywhere
                        color: theme.foreground
                        font.family: "monospace"
                        font.pixelSize: 12
                    }
                    Label {
                        objectName: "diagnosticsErrorMeta"
                        visible: text.length > 0
                        text: modelData.meta
                        color: theme.colors.muted
                        font.pixelSize: 12
                        bottomPadding: 6
                    }
                }
            }
            Label {
                objectName: "diagnosticsEarlierTitle"
                visible: backend.diagnostics.earlier.length > 0
                Layout.leftMargin: 16
                Layout.topMargin: 6
                text: qsTr("Before the last launch")
                color: theme.colors.muted
                font.pixelSize: 12
                font.bold: true
            }
            Repeater {
                model: backend.diagnostics.earlier
                delegate: ColumnLayout {
                    required property var modelData
                    required property int index
                    objectName: "diagnosticsEarlier-" + index
                    Layout.fillWidth: true
                    Layout.leftMargin: 16
                    Layout.rightMargin: 16
                    spacing: 0
                    TextEdit {
                        Layout.fillWidth: true
                        topPadding: 6
                        text: modelData.message
                        readOnly: true
                        selectByMouse: true
                        wrapMode: TextEdit.WrapAnywhere
                        color: theme.foreground
                        font.family: "monospace"
                        font.pixelSize: 12
                    }
                    Label { text: modelData.meta; color: theme.colors.muted; font.pixelSize: 12; bottomPadding: 6 }
                }
            }

            Button {
                objectName: "diagnosticsCopy"
                Layout.leftMargin: 16
                Layout.topMargin: 12
                font.capitalization: Font.MixedCase
                text: backend.diagnostics.copied ? "✓  " + qsTr("Copied") : qsTr("Copy Diagnostics")
                onClicked: backend.diagnostics.copy()
            }
            Item { Layout.preferredHeight: 16 }
        }
    }
}
