// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Usage, under Settings (HQ's spec 3x-morepages §15): the whole gateway's use over 7, 30 or 90 days, every bot
// together: tokens, sessions and estimated cost, tokens by day, and the models and skills used most.
Item {
    id: page
    objectName: "usageView"
    readonly property var usage: backend.usage

    component Heading: Label {
        Layout.leftMargin: 16
        Layout.topMargin: 12
        color: theme.colors.muted
        font.pixelSize: 12
        font.bold: true
    }
    component Tile: Rectangle {
        property string label
        property string value
        Layout.fillWidth: true
        implicitHeight: tileColumn.implicitHeight + 20
        radius: theme.radius
        color: theme.colors.selection
        ColumnLayout {
            id: tileColumn
            anchors.fill: parent
            anchors.margins: 10
            spacing: 2
            Label { text: label; color: theme.colors.muted; font.pixelSize: 12 }
            Label { objectName: "tileValue"; text: value; font.pixelSize: 20; font.bold: true }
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
                    objectName: "usageBack"
                    flat: true
                    font.capitalization: Font.MixedCase
                    text: "‹  " + qsTr("Settings")
                    onClicked: backend.settings.back()
                }
                Item { Layout.fillWidth: true }
                Repeater {
                    model: [7, 30, 90]
                    delegate: Button {
                        required property int modelData
                        objectName: "usageDays-" + modelData
                        flat: true
                        checkable: true
                        checked: page.usage.days === modelData
                        font.capitalization: Font.MixedCase
                        text: qsTr("%n days", "", modelData)
                        onClicked: page.usage.load(modelData)
                    }
                }
            }
            Label {
                objectName: "usageError"
                visible: page.usage.error.length > 0
                Layout.leftMargin: 16
                Layout.rightMargin: 16
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: theme.colors.red
                text: page.usage.error
            }
            ColumnLayout {
                objectName: "usageEmpty"
                visible: page.usage.empty && page.usage.error.length === 0
                Layout.leftMargin: 16
                Layout.topMargin: 12
                Label { text: qsTr("No Usage Yet"); font.bold: true }
                Label { text: qsTr("Usage shows up after your bots have worked."); color: theme.colors.muted }
            }

            ColumnLayout {
                visible: !page.usage.empty && page.usage.error.length === 0
                Layout.fillWidth: true
                spacing: 4
                RowLayout {
                    Layout.fillWidth: true
                    Layout.leftMargin: 16
                    Layout.rightMargin: 16
                    spacing: 8
                    Tile { objectName: "usageTokens"; label: qsTr("Tokens"); value: page.usage.tokens }
                    Tile { objectName: "usageSessions"; label: qsTr("Sessions"); value: page.usage.sessions }
                    Tile { objectName: "usageCost"; label: qsTr("Est. Cost"); value: page.usage.cost }
                }

                Heading { text: qsTr("Daily Tokens") }
                Item {
                    objectName: "usageChart"
                    Layout.fillWidth: true
                    Layout.leftMargin: 16
                    Layout.rightMargin: 16
                    Layout.preferredHeight: 140
                    Accessible.role: Accessible.Chart
                    Accessible.name: qsTr("Daily tokens, %n days.", "", page.usage.daily.length) + " " + page.usage.peak
                    Row {
                        id: bars
                        anchors.fill: parent
                        spacing: page.usage.daily.length > 40 ? 1 : 3
                        Repeater {
                            model: page.usage.daily
                            delegate: Item {
                                required property var modelData
                                width: Math.max(1, (bars.width - bars.spacing * (page.usage.daily.length - 1)) / Math.max(1, page.usage.daily.length))
                                height: bars.height
                                Rectangle {
                                    anchors.bottom: parent.bottom
                                    width: parent.width
                                    height: Math.max(modelData.share > 0 ? 2 : 0, parent.height * modelData.share)
                                    radius: 2
                                    color: theme.accent
                                }
                                ToolTip.visible: barMouse.containsMouse
                                ToolTip.text: modelData.day + ": " + modelData.tokens
                                MouseArea { id: barMouse; anchors.fill: parent; hoverEnabled: true }
                            }
                        }
                    }
                }
                Label {
                    objectName: "usagePeak"
                    visible: text.length > 0
                    Layout.leftMargin: 16
                    text: page.usage.peak
                    color: theme.colors.muted
                    font.pixelSize: 12
                }

                Heading { text: qsTr("By Model"); visible: page.usage.models.length > 0 }
                Repeater {
                    model: page.usage.models
                    delegate: RowLayout {
                        required property var modelData
                        required property int index
                        objectName: "usageModel-" + index
                        Layout.fillWidth: true
                        Layout.leftMargin: 16
                        Layout.rightMargin: 16
                        Label { text: modelData.name; Layout.fillWidth: true; elide: Text.ElideRight }
                        Label { text: modelData.detail; color: theme.colors.muted }
                    }
                }
                Heading { text: qsTr("Top Skills"); visible: page.usage.skills.length > 0 }
                Repeater {
                    model: page.usage.skills
                    delegate: RowLayout {
                        required property var modelData
                        required property int index
                        objectName: "usageSkill-" + index
                        Layout.fillWidth: true
                        Layout.leftMargin: 16
                        Layout.rightMargin: 16
                        Label { text: modelData.name; Layout.fillWidth: true; elide: Text.ElideRight }
                        Label { text: modelData.detail; color: theme.colors.muted }
                    }
                }
            }
            Item { Layout.preferredHeight: 16 }
        }
    }
}
