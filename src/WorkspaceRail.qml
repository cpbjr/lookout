// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// HQ's rail (WorkspaceRail): Bots, Chats (HQ's Sessions) and Projects first, the pinned pages under it, More for every page with a pin for each, and
// Settings at the foot. A pin's right-click menu moves it or takes it off.
Rectangle {
    id: rail
    objectName: "workspaceRail"
    // The panel beside the rail shows `side` ("bots", "chats" or "projects"), with no page over it.
    signal sideAsked(string side)
    // Which side the panel shows now.
    property string side: "bots"
    // Any other place opened: the window closes an overlaid sidebar and gives the composer the keyboard.
    signal opened()
    implicitWidth: 56
    color: theme.background

    // Every page the rail can pin, in HQ's order. `shown` and `open` come from each page's backend.
    readonly property var places: [
        { key: "kanban", name: "kanbanPlace", icon: "square-kanban", label: qsTr("Kanban"),
          available: backend.kanban.available, shown: backend.kanban.shown, enabled: true, count: 0 },
        { key: "jobs", name: "jobsPlace", icon: "alarm-clock", label: qsTr("Jobs"), available: true,
          shown: backend.jobs.shown, enabled: backend.status === "connected" || backend.jobs.total > 0, count: 0 },
        { key: "artifacts", name: "artifactsPlace", icon: "folder-open", label: qsTr("Artifacts"), available: true,
          shown: backend.artifacts.shown, enabled: backend.status === "connected" || backend.artifacts.total > 0, count: 0 },
        { key: "tasks", name: "tasksPlace", icon: "square-check-big", label: qsTr("Tasks"),
          available: backend.tasks.available, shown: backend.tasks.shown, enabled: true, count: 0 },
        { key: "tiles", name: "tilesPlace", icon: "layout-grid", label: qsTr("Tiles"), available: true,
          shown: backend.tiles.shown, enabled: true, count: backend.tiles.count },
        { key: "briefs", name: "briefsPlace", icon: "newspaper", label: qsTr("Briefs"), available: true,
          shown: backend.briefs.shown, enabled: backend.status === "connected" || backend.briefs.groups.length > 0,
          count: backend.briefs.unread },
        { key: "gbrain", name: "gbrainPlace", icon: "brain", label: qsTr("GBrain"),
          available: backend.gbrain.available || backend.gbrain.shown, shown: backend.gbrain.shown,
          enabled: backend.status === "connected", count: 0 },
        { key: "capabilities", name: "capabilitiesPlace", icon: "puzzle", label: qsTr("Capabilities"), available: true,
          shown: backend.capabilities.shown && backend.capabilities.tab !== "marketplace", enabled: backend.status === "connected", count: 0 },
        { key: "marketplace", name: "marketplacePlace", icon: "store", label: qsTr("Marketplace"), available: true,
          shown: backend.capabilities.shown && backend.capabilities.tab === "marketplace", enabled: backend.status === "connected", count: 0 }
    ]
    function show(key) {
        switch (key) {
        case "kanban": backend.kanban.show(); break
        case "jobs": backend.jobs.show(); break
        case "artifacts": backend.artifacts.show(); break
        case "tasks": backend.tasks.show(); break
        case "tiles": backend.tiles.show(); break
        case "briefs": backend.briefs.show(); break
        case "gbrain": backend.gbrain.show(backend.botProfile); break
        case "capabilities": backend.capabilities.show(backend.botProfile); break
        case "marketplace":
            backend.capabilities.show(backend.botProfile)
            backend.capabilities.pickTab("marketplace")
            backend.marketplace.load()
            break
        case "settings": backend.settings.show(); break
        }
        rail.opened()
    }
    function pinned(key) { return backend.railPins.indexOf(key) >= 0 }

    // One square button: an icon, its name as a tip, a pill behind it while its page shows, and a count.
    component RailButton: AbstractButton {
        id: button
        property string iconName: ""
        property string label: ""
        property bool highlighted: false
        property int count: 0
        implicitWidth: 40
        implicitHeight: 40
        Layout.alignment: Qt.AlignHCenter
        focusPolicy: Qt.TabFocus
        text: label + (count > 0 ? "  ·  " + count : "")
        Accessible.name: text
        ToolTip.visible: hovered
        ToolTip.delay: 500
        ToolTip.text: label
        background: Rectangle {
            radius: 10
            color: button.highlighted ? Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.16)
                 : button.hovered || button.activeFocus ? theme.colors.selection : "transparent"
        }
        contentItem: Item {
            Image {
                anchors.centerIn: parent
                width: 20
                height: 20
                sourceSize: Qt.size(40, 40)
                source: theme.icon(button.iconName, button.highlighted ? theme.accent : button.enabled ? theme.foreground : theme.colors.muted)
            }
            Rectangle {
                visible: button.count > 0
                anchors.right: parent.right
                anchors.top: parent.top
                anchors.margins: -2
                width: Math.max(16, countLabel.implicitWidth + 8)
                height: 16
                radius: 8
                color: theme.accent
                Label {
                    id: countLabel
                    anchors.centerIn: parent
                    text: button.count > 99 ? "99+" : button.count
                    color: theme.accentForeground
                    font.pixelSize: 10
                    font.bold: true
                }
            }
        }
    }

    Rectangle {
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        anchors.right: parent.right
        width: 1
        color: theme.colors.selection
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.topMargin: 12
        anchors.bottomMargin: 12
        anchors.rightMargin: 1
        spacing: 6

        // HQ's first two, Bots and Sessions, and Projects: each shows its panel beside the chat.
        RailButton {
            objectName: "railBots"
            iconName: "bot"
            label: qsTr("Bots")
            highlighted: !win.pageOpen && rail.side === "bots"
            onClicked: rail.sideAsked("bots")
        }
        RailButton {
            objectName: "sidebarChats"
            iconName: "history"
            label: qsTr("Chats")
            highlighted: !win.pageOpen && rail.side === "chats"
            onClicked: rail.sideAsked("chats")
        }
        RailButton {
            objectName: "sidebarProjects"
            iconName: "folder"
            label: qsTr("Projects")
            highlighted: !win.pageOpen && rail.side === "projects"
            onClicked: rail.sideAsked("projects")
        }
        Rectangle {
            Layout.alignment: Qt.AlignHCenter
            Layout.preferredWidth: 24
            Layout.preferredHeight: 1
            color: theme.colors.selection
        }
        // The pins, in their order; a page that isn't there (Kanban before the gateway has it) waits hidden.
        Repeater {
            model: backend.railPins
            delegate: RailButton {
                id: pin
                required property string modelData
                required property int index
                readonly property var place: rail.places.find(p => p.key === modelData)
                objectName: place ? place.name : ""
                visible: !!place && place.available
                enabled: !!place && place.enabled
                iconName: place ? place.icon : ""
                label: place ? place.label : ""
                count: place ? place.count : 0
                highlighted: !!place && place.shown
                onClicked: rail.show(modelData)
                TapHandler {
                    acceptedButtons: Qt.RightButton
                    onTapped: {
                        pinMenu.key = pin.modelData
                        pinMenu.popup()
                    }
                }
            }
        }
        RailButton {
            id: moreButton
            objectName: "railMore"
            iconName: "ellipsis"
            label: qsTr("More")
            highlighted: morePopup.visible || rail.places.some(p => p.shown && !rail.pinned(p.key))
            onClicked: morePopup.visible ? morePopup.close() : morePopup.open()
        }
        Item { Layout.fillHeight: true }
        RailButton {
            objectName: "settingsPlace"
            iconName: "settings"
            label: qsTr("Settings")
            highlighted: backend.settings.shown
            onClicked: rail.show("settings")
        }
    }

    Menu {
        id: pinMenu
        objectName: "railPinMenu"
        property string key: ""
        MenuItem {
            objectName: "railPinUp"
            text: qsTr("Move Up")
            enabled: backend.railPins.indexOf(pinMenu.key) > 0
            onTriggered: backend.movePin(pinMenu.key, -1)
        }
        MenuItem {
            objectName: "railPinDown"
            text: qsTr("Move Down")
            enabled: backend.railPins.indexOf(pinMenu.key) < backend.railPins.length - 1
            onTriggered: backend.movePin(pinMenu.key, 1)
        }
        MenuSeparator {}
        MenuItem {
            objectName: "railUnpin"
            text: qsTr("Unpin")
            onTriggered: backend.pinPlace(pinMenu.key, false)
        }
    }

    // More: every page, each with a pin (HQ's Workspace popover).
    Popup {
        id: morePopup
        objectName: "railMorePopup"
        x: rail.width + 4
        y: Math.max(0, Math.min(moreButton.y, rail.height - height - 8))
        padding: 6
        width: 240
        background: Rectangle {
            radius: theme.radius
            color: theme.background
            border.color: theme.colors.selection
        }
        contentItem: ColumnLayout {
            spacing: 2
            Label {
                Layout.leftMargin: 8
                Layout.topMargin: 4
                Layout.bottomMargin: 2
                text: qsTr("Pages")
                color: theme.colors.muted
                font.pixelSize: 12
                font.bold: true
            }
            Repeater {
                model: rail.places.filter(p => p.available)
                delegate: RowLayout {
                    id: row
                    required property var modelData
                    Layout.fillWidth: true
                    spacing: 2
                    ItemDelegate {
                        objectName: "more-" + row.modelData.key
                        Layout.fillWidth: true
                        enabled: row.modelData.enabled
                        highlighted: row.modelData.shown
                        topPadding: 6
                        bottomPadding: 6
                        text: row.modelData.label + (row.modelData.count > 0 ? "  ·  " + row.modelData.count : "")
                        icon.source: theme.icon(row.modelData.icon, theme.foreground)
                        icon.width: 18
                        icon.height: 18
                        onClicked: {
                            morePopup.close()
                            rail.show(row.modelData.key)
                        }
                    }
                    ToolButton {
                        readonly property bool on: rail.pinned(row.modelData.key)
                        objectName: "morePin-" + row.modelData.key
                        icon.source: theme.icon(on ? "pin-off" : "pin", on ? theme.accent : theme.colors.muted)
                        icon.width: 16
                        icon.height: 16
                        Accessible.name: on ? qsTr("Unpin") : qsTr("Pin")
                        ToolTip.visible: hovered
                        ToolTip.delay: 500
                        ToolTip.text: on ? qsTr("Unpin from the rail") : qsTr("Pin to the rail")
                        onClicked: backend.pinPlace(row.modelData.key, !on)
                    }
                }
            }
        }
    }
}
