// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// The Capabilities page (HQ's spec 3x-capabilities): one bot's skills, tools, connectors and plugins, each with a
// switch. A switch shows its new state at once; if the gateway refuses, it goes back and a notice says why.
Item {
    id: page
    objectName: "capabilitiesView"
    readonly property var caps: backend.capabilities

    ColumnLayout {
        anchors.fill: parent
        spacing: 8

        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: 16
            Layout.rightMargin: 8
            Label {
                text: qsTr("Bot")
                color: theme.colors.muted
            }
            ComboBox {
                id: botPicker
                objectName: "capabilitiesBot"
                Layout.preferredWidth: 200
                model: backend.bots
                textRole: "name"
                valueRole: "profile"
                Component.onCompleted: currentIndex = indexOfValue(page.caps.bot)
                Connections {
                    target: page.caps
                    function onChanged() {
                        const at = botPicker.indexOfValue(page.caps.bot)
                        if (at >= 0 && at !== botPicker.currentIndex)
                            botPicker.currentIndex = at
                    }
                }
                onActivated: page.caps.pickBot(currentValue)
            }
            TextField {
                objectName: "capabilitiesSearch"
                Layout.fillWidth: true
                Layout.leftMargin: 8
                placeholderText: page.caps.tab === "skills" ? qsTr("Search Skills")
                               : page.caps.tab === "tools" ? qsTr("Search Tools")
                               : page.caps.tab === "connectors" ? qsTr("Search Connectors") : qsTr("Search Plugins")
                selectByMouse: true
                text: page.caps.search
                onTextEdited: page.caps.search = text
            }
            Button {
                objectName: "capabilitiesRefresh"
                flat: true
                focusPolicy: Qt.NoFocus
                text: "⟳"
                enabled: backend.status === "connected" && !page.caps.loading
                Accessible.name: qsTr("Refresh")
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Refresh")
                onClicked: page.caps.refresh()
            }
        }

        // Skills · Tools · Connectors · Plugins.
        Row {
            objectName: "capabilitiesTabs"
            Layout.leftMargin: 16
            spacing: 8
            Repeater {
                model: [
                    { key: "skills", label: qsTr("Skills") },
                    { key: "tools", label: qsTr("Tools") },
                    { key: "connectors", label: qsTr("Connectors") },
                    { key: "plugins", label: qsTr("Plugins") }
                ]
                delegate: AbstractButton {
                    id: tabButton
                    required property var modelData
                    readonly property bool selected: page.caps.tab === modelData.key
                    objectName: "capabilitiesTab-" + modelData.key
                    height: 32
                    leftPadding: 14
                    rightPadding: 14
                    Accessible.name: modelData.label
                    onClicked: page.caps.pickTab(modelData.key)
                    background: Rectangle {
                        radius: height / 2
                        color: tabButton.selected ? Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.16) : theme.colors.selection
                    }
                    contentItem: Label {
                        text: tabButton.modelData.label
                        color: tabButton.selected ? theme.accent : theme.foreground
                        font.bold: tabButton.selected
                        verticalAlignment: Text.AlignVCenter
                    }
                }
            }
        }

        BusyIndicator {
            objectName: "capabilitiesLoading"
            Layout.alignment: Qt.AlignHCenter
            Layout.topMargin: 40
            visible: page.caps.loading && list.count === 0
            running: visible
        }
        ColumnLayout {
            objectName: "capabilitiesError"
            Layout.alignment: Qt.AlignHCenter
            Layout.topMargin: 40
            visible: !page.caps.loading && list.count === 0 && page.caps.error.length > 0
            Label {
                Layout.alignment: Qt.AlignHCenter
                font.bold: true
                text: page.caps.tab === "skills" ? qsTr("Skills failed to load")
                    : page.caps.tab === "tools" ? qsTr("Tools failed to load")
                    : page.caps.tab === "connectors" ? qsTr("Connectors failed to load") : qsTr("Plugins failed to load")
            }
            Label {
                Layout.alignment: Qt.AlignHCenter
                Layout.maximumWidth: 460
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                color: theme.colors.muted
                text: page.caps.error
            }
            Button {
                objectName: "capabilitiesTryAgain"
                Layout.alignment: Qt.AlignHCenter
                font.capitalization: Font.MixedCase
                text: qsTr("Try Again")
                onClicked: page.caps.refresh()
            }
        }
        Label {
            objectName: "capabilitiesEmpty"
            Layout.alignment: Qt.AlignHCenter
            Layout.topMargin: 40
            visible: !page.caps.loading && list.count === 0 && page.caps.error.length === 0
            color: theme.colors.muted
            text: page.caps.emptyText
        }

        ListView {
            id: list
            objectName: "capabilitiesList"
            Layout.fillWidth: true
            Layout.fillHeight: true
            visible: count > 0
            clip: true
            model: page.caps.items
            ScrollBar.vertical: ScrollBar {}
            footer: Label {
                width: list.width
                leftPadding: 16
                topPadding: 12
                bottomPadding: 12
                text: page.caps.footer
                color: theme.colors.muted
                font.pixelSize: 12
            }
            delegate: ItemDelegate {
                id: row
                required property int index
                required property string key
                required property string title
                required property string description
                required property string meta
                required property string warn
                required property bool on
                required property bool canToggle
                required property string why
                required property bool busy
                objectName: "capabilityRow-" + index
                width: list.width
                topPadding: 10
                bottomPadding: 10
                hoverEnabled: false
                Accessible.name: title + (on ? ", " + qsTr("on") : ", " + qsTr("off"))
                contentItem: RowLayout {
                    spacing: 16
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 2
                        Label {
                            Layout.fillWidth: true
                            text: row.title
                            font.bold: true
                            elide: Text.ElideRight
                        }
                        Label {
                            Layout.fillWidth: true
                            visible: row.description.length > 0
                            text: row.description
                            color: theme.colors.muted
                            wrapMode: Text.Wrap
                            maximumLineCount: 2
                            elide: Text.ElideRight
                        }
                        RowLayout {
                            spacing: 6
                            visible: row.meta.length > 0 || row.warn.length > 0 || row.why.length > 0
                            Label {
                                visible: row.meta.length > 0
                                text: row.meta
                                color: theme.colors.muted
                                font.pixelSize: 12
                            }
                            Label {
                                visible: row.warn.length > 0
                                text: (row.meta.length > 0 ? "· " : "") + row.warn
                                color: theme.colors.orange
                                font.pixelSize: 12
                            }
                            Label {
                                visible: row.why.length > 0
                                text: row.why
                                color: theme.colors.muted
                                font.pixelSize: 12
                            }
                        }
                    }
                    Switch {
                        objectName: "capabilitySwitch-" + row.index
                        visible: row.canToggle
                        enabled: !row.busy && backend.status === "connected"
                        checked: row.on
                        Accessible.name: row.title
                        onToggled: {
                            const want = checked
                            checked = Qt.binding(() => row.on)
                            page.caps.toggle(row.key, want)
                        }
                    }
                }
            }
        }
    }
}
