// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// HQ 2's window tabs (WindowTabs.tsx): Back and Forward, a tab for every chat you opened across bots, New Chat, and
// ▾ with every tab. A tab's right-click menu pins it, moves it, or closes it, the others, those to its right or all.
RowLayout {
    id: bar
    objectName: "windowTabs"
    // A tab opened over a page: the window closes the page first.
    signal opening()
    spacing: 4
    readonly property var tabs: backend.windowTabs

    onWidthChanged: backend.setWindowTabRoom(track.width)
    Component.onCompleted: backend.setWindowTabRoom(track.width)

    component BarButton: ToolButton {
        id: button
        property string iconName: ""
        property string tip: ""
        focusPolicy: Qt.TabFocus
        icon.source: theme.icon(iconName, enabled ? theme.foreground : theme.colors.muted)
        icon.width: 16
        icon.height: 16
        Accessible.name: tip
        ToolTip.visible: hovered
        ToolTip.delay: 500
        ToolTip.text: tip
    }

    BarButton {
        objectName: "tabBack"
        iconName: "chevron-left"
        tip: qsTr("Go back (Alt+Left)")
        enabled: bar.tabs.canGoBack
        onClicked: {
            bar.opening()
            backend.goBack()
        }
    }
    BarButton {
        objectName: "tabForward"
        iconName: "chevron-right"
        tip: qsTr("Go forward (Alt+Right)")
        enabled: bar.tabs.canGoForward
        onClicked: {
            bar.opening()
            backend.goForward()
        }
    }

    ListView {
        id: track
        objectName: "windowTabTrack"
        Layout.fillWidth: true
        Layout.preferredHeight: 32
        orientation: ListView.Horizontal
        spacing: 2
        clip: true
        interactive: contentWidth > width
        boundsBehavior: Flickable.StopAtBounds
        model: bar.tabs
        onWidthChanged: backend.setWindowTabRoom(width)
        Accessible.role: Accessible.PageTabList
        Accessible.name: qsTr("Open chats")
        delegate: AbstractButton {
            id: tab
            required property string tabKey
            required property string title
            required property string detail
            required property bool isPinned
            required property bool isCurrent
            required property bool isWorking
            required property bool isUnread
            required property bool isSession
            required property int tabGroup
            required property int index
            objectName: "windowTab-" + index
            width: Math.min(210, Math.max(120, track.width / Math.max(1, track.count)))
            height: 32
            focusPolicy: Qt.TabFocus
            Accessible.role: Accessible.PageTab
            Accessible.name: title
            Accessible.description: [isSession ? detail : qsTr("Bot Chat"), isPinned ? qsTr("Pinned") : ""].filter(x => x).join(" · ")
            ToolTip.visible: hovered
            ToolTip.delay: 600
            ToolTip.text: title + " · " + Accessible.description
            onClicked: {
                bar.opening()
                backend.openWindowTab(tabKey)
            }
            Keys.onDeletePressed: backend.closeWindowTab(tabKey)
            Keys.onMenuPressed: tabMenu.openFor(tab)
            TapHandler {
                acceptedButtons: Qt.RightButton
                onTapped: tabMenu.openFor(tab)
            }
            TapHandler {
                acceptedButtons: Qt.MiddleButton
                onTapped: backend.closeWindowTab(tab.tabKey)
            }
            background: Rectangle {
                radius: 8
                color: tab.isCurrent ? theme.colors.selection
                     : tab.hovered ? Qt.rgba(theme.colors.selection.r, theme.colors.selection.g, theme.colors.selection.b, 0.5) : "transparent"
                border.color: tab.isCurrent ? Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.45) : "transparent"
            }
            contentItem: RowLayout {
                spacing: 6
                Image {
                    Layout.leftMargin: 8
                    Layout.preferredWidth: 14
                    Layout.preferredHeight: 14
                    sourceSize: Qt.size(28, 28)
                    source: theme.icon(tab.isPinned ? "pin" : tab.isSession ? "message-circle" : "bot",
                                       tab.isCurrent ? theme.accent : theme.colors.muted)
                }
                Label {
                    Layout.fillWidth: true
                    text: tab.title
                    elide: Text.ElideRight
                    font.bold: tab.isUnread
                    color: tab.isCurrent ? theme.foreground : theme.colors.muted
                }
                // Working, or a reply you haven't seen.
                Rectangle {
                    visible: tab.isWorking || tab.isUnread
                    Layout.preferredWidth: 7
                    Layout.preferredHeight: 7
                    radius: 3.5
                    color: tab.isWorking ? theme.colors.yellow || theme.accent : theme.accent
                }
                ToolButton {
                    objectName: "windowTabClose-" + tab.index
                    Layout.preferredWidth: 20
                    Layout.preferredHeight: 20
                    Layout.rightMargin: 4
                    focusPolicy: Qt.NoFocus
                    opacity: tab.hovered || tab.isCurrent ? 1 : 0
                    icon.source: theme.icon("x", theme.colors.muted)
                    icon.width: 12
                    icon.height: 12
                    Accessible.name: qsTr("Close tab for %1").arg(tab.title)
                    onClicked: backend.closeWindowTab(tab.tabKey)
                }
            }
        }
    }

    BarButton {
        objectName: "windowTabNew"
        iconName: "plus"
        tip: qsTr("New chat (Ctrl+N)")
        enabled: backend.status === "connected"
        onClicked: {
            bar.opening()
            backend.newChat()
        }
    }
    BarButton {
        objectName: "windowTabsAll"
        iconName: "chevron-down"
        tip: qsTr("All open tabs")
        visible: bar.tabs.count > 0
        onClicked: allMenu.popup(this, 0, height)
    }

    Menu {
        id: tabMenu
        objectName: "windowTabMenu"
        property string key: ""
        property int index: -1
        property int group: -1
        property bool pinned: false
        function openFor(tab) {
            key = tab.tabKey
            index = tab.index
            group = tab.tabGroup
            pinned = tab.isPinned
            popup(tab, 0, tab.height)
        }
        function groupAt(i) {
            const it = track.itemAtIndex(i)
            return it ? it.tabGroup : -2
        }
        MenuItem {
            objectName: "windowTabPin"
            text: tabMenu.pinned ? qsTr("Unpin Tab") : qsTr("Pin Tab")
            onTriggered: backend.pinWindowTab(tabMenu.key, !tabMenu.pinned)
        }
        MenuItem {
            objectName: "windowTabLeft"
            text: qsTr("Move Tab Left")
            enabled: tabMenu.groupAt(tabMenu.index - 1) === tabMenu.group
            onTriggered: backend.moveWindowTab(tabMenu.key, -1)
        }
        MenuItem {
            objectName: "windowTabRight"
            text: qsTr("Move Tab Right")
            enabled: tabMenu.groupAt(tabMenu.index + 1) === tabMenu.group
            onTriggered: backend.moveWindowTab(tabMenu.key, 1)
        }
        MenuSeparator {}
        MenuItem {
            objectName: "windowTabCloseOne"
            text: qsTr("Close Tab")
            onTriggered: backend.closeWindowTab(tabMenu.key)
        }
        MenuItem {
            objectName: "windowTabCloseOthers"
            text: qsTr("Close Other Tabs")
            visible: bar.tabs.count > 1
            height: visible ? implicitHeight : 0
            onTriggered: backend.closeWindowTab(tabMenu.key, "others")
        }
        MenuItem {
            objectName: "windowTabCloseRight"
            text: qsTr("Close Tabs to the Right")
            visible: tabMenu.index < bar.tabs.count - 1
            height: visible ? implicitHeight : 0
            onTriggered: backend.closeWindowTab(tabMenu.key, "right")
        }
        MenuItem {
            objectName: "windowTabCloseAll"
            text: qsTr("Close All Tabs")
            visible: bar.tabs.count > 1
            height: visible ? implicitHeight : 0
            onTriggered: backend.closeWindowTab(tabMenu.key, "all")
        }
    }

    // ▾: every tab, the one on show ticked, then Close Inactive Tabs and Close All Tabs.
    Menu {
        id: allMenu
        objectName: "windowTabsAllMenu"
        Instantiator {
            model: bar.tabs
            delegate: MenuItem {
                required property string tabKey
                required property string title
                required property string detail
                required property bool isCurrent
                required property int index
                objectName: "windowTabsAll-" + index
                text: detail.length > 0 ? title + "  ·  " + detail : title
                checkable: true
                checked: isCurrent
                onTriggered: {
                    bar.opening()
                    backend.openWindowTab(tabKey)
                }
            }
            onObjectAdded: (index, object) => allMenu.insertItem(index, object)
            onObjectRemoved: (index, object) => allMenu.removeItem(object)
        }
        MenuSeparator {}
        MenuItem {
            objectName: "windowTabsCloseInactive"
            text: qsTr("Close Inactive Tabs")
            enabled: bar.tabs.count > 1
            onTriggered: backend.closeWindowTab(bar.tabs.current, "inactive")
        }
        MenuItem {
            objectName: "windowTabsCloseAll"
            text: qsTr("Close All Tabs")
            onTriggered: backend.closeWindowTab(bar.tabs.current, "all")
        }
    }
}
