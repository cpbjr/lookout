// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// In Header's Steps sheet (spec 1x-activity, §10.4): a reply's calls in order, one row each in Hermes's own words
// with its command under it, a spinner while it runs and Failed when it failed; the live reply's as they come.
// A row opens its step. Copy takes every line.
Dialog {
    id: sheet
    objectName: "stepsSheet"
    property int key: 0
    property bool live: false
    property var lines: []
    signal openStep(var step)

    function show(replyKey, isLive) {
        key = replyKey
        live = isLive
        refresh()
        open()
    }
    function refresh() { lines = key !== 0 ? backend.messages.stepLines(key) : [] }

    anchors.centerIn: parent
    modal: true
    width: Math.min(parent.width - 48, 560)
    height: Math.min(parent.height - 48, 520)
    title: qsTr("Steps")
    standardButtons: Dialog.Close

    Connections {
        target: backend.messages
        enabled: sheet.visible
        function onDataChanged() { sheet.refresh() }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 8
        Label {
            text: qsTr("%n steps", "", sheet.lines.length)
            color: theme.colors.muted
        }
        Label {
            visible: sheet.lines.length === 0
            objectName: "stepsSheetEmpty"
            text: sheet.live ? qsTr("No steps yet.") : qsTr("This reply ran no tools.")
            color: theme.colors.muted
        }
        ScrollView {
            Layout.fillWidth: true
            Layout.fillHeight: true
            contentWidth: availableWidth
            ColumnLayout {
                width: parent.width
                spacing: 0
                Repeater {
                    model: sheet.lines
                    delegate: ItemDelegate {
                        id: stepRow
                        required property var modelData
                        required property int index
                        objectName: "stepsSheet-" + index
                        Layout.fillWidth: true
                        topPadding: 11
                        bottomPadding: 11
                        onClicked: sheet.openStep(modelData.step)
                        contentItem: RowLayout {
                            spacing: 8
                            Label {
                                Layout.alignment: Qt.AlignTop
                                Layout.preferredWidth: 22
                                text: stepRow.modelData.emoji
                            }
                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 4
                                Label {
                                    Layout.fillWidth: true
                                    text: stepRow.modelData.text
                                    color: stepRow.modelData.failed ? theme.colors.red : theme.foreground
                                    wrapMode: Text.Wrap
                                    textFormat: Text.PlainText
                                }
                                Label {
                                    visible: (stepRow.modelData.code || "").length > 0
                                    Layout.fillWidth: true
                                    text: stepRow.modelData.code || ""
                                    font.family: "monospace"
                                    font.pixelSize: 12
                                    wrapMode: Text.WrapAnywhere
                                    maximumLineCount: 3
                                    elide: Text.ElideRight
                                    textFormat: Text.PlainText
                                    padding: 4
                                    background: Rectangle { color: theme.colors.selection; radius: 6 }
                                }
                            }
                            BusyIndicator {
                                visible: !!stepRow.modelData.running
                                running: visible
                                Layout.preferredWidth: 16
                                Layout.preferredHeight: 16
                            }
                            Label {
                                visible: !!stepRow.modelData.failed
                                text: qsTr("Failed")
                                color: theme.colors.red
                                font.pixelSize: 12
                            }
                        }
                    }
                }
            }
        }
        Button {
            objectName: "stepsSheetCopy"
            text: qsTr("Copy")
            enabled: sheet.lines.length > 0
            onClicked: backend.copyText(sheet.lines.map(line => line.copy).join("\n"))
        }
    }
}
