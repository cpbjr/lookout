// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Chat tabs over a bot's chat (HQ's SessionStrip): Bot Chat first, then up to seven of its other chats, each with
// a dot when it works, needs you or is unread. A tab opens its chat; right-click (or the Menu key, or Shift+F10) for
// Pin, Mark as Read, Archive and Remove from Tabs. All N lists every chat of the bot; + starts a new one.
RowLayout {
    id: bar
    objectName: "chatTabs"
    readonly property var tabs: backend.chatTabs
    spacing: 4
    Accessible.role: Accessible.PageTabList
    Accessible.name: qsTr("Chat tabs for %1").arg(backend.botName)

    component Dot: Rectangle {
        property bool working: false
        property bool needs: false
        property bool unread: false
        visible: working || needs || unread
        width: 7
        height: 7
        radius: 3.5
        color: needs ? theme.colors.orange : working ? theme.colors.green : theme.accent
        Accessible.role: Accessible.Indicator
        Accessible.name: needs ? qsTr("Needs you") : working ? qsTr("Working") : qsTr("Unread")
    }
    component TabButton: Button {
        id: tab
        property bool current: false
        property bool working: false
        property bool needs: false
        property bool unread: false
        property string label: ""
        property string tip: ""
        flat: true
        checkable: false
        highlighted: current
        font.capitalization: Font.MixedCase
        Layout.maximumWidth: 200
        implicitHeight: 30
        ToolTip.visible: hovered && tip.length > 0
        ToolTip.delay: 600
        ToolTip.text: tip
        Accessible.name: label
        contentItem: RowLayout {
            spacing: 6
            Dot { working: tab.working; needs: tab.needs; unread: tab.unread }
            Label {
                Layout.fillWidth: true
                text: tab.label
                elide: Text.ElideRight
                font.bold: tab.current
                color: tab.current ? theme.accent : theme.colors.foreground
            }
        }
        background: Rectangle {
            radius: theme.radius
            color: tab.current ? theme.colors.selection : tab.hovered ? Qt.rgba(theme.colors.selection.r, theme.colors.selection.g, theme.colors.selection.b, 0.5) : "transparent"
            border.color: tab.activeFocus ? theme.accent : "transparent"
        }
    }

    TabButton {
        id: mainTab
        objectName: "chatTabMain"
        label: qsTr("Bot Chat")
        current: bar.tabs.current.length === 0
        working: bar.tabs.mainWorking
        needs: bar.tabs.mainNeeds
        unread: bar.tabs.mainUnread
        tip: backend.botName
        onClicked: backend.openChatTab("")
        Keys.onPressed: (event) => bar.keys(event, -1)
    }
    ListView {
        id: track
        objectName: "chatTabTrack"
        Layout.fillWidth: true
        Layout.preferredHeight: 30
        orientation: ListView.Horizontal
        spacing: 4
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        model: bar.tabs
        currentIndex: -1
        delegate: TabButton {
            required property int index
            required property string tabId
            required property string title
            required property string hint
            required property bool isWorking
            required property bool isNeeds
            required property bool isUnread
            required property bool isPinned
            required property bool isCurrent
            required property bool removable
            readonly property bool pinned: isPinned
            objectName: "chatTab-" + tabId
            label: title
            tip: hint
            current: isCurrent
            working: isWorking
            needs: isNeeds
            unread: isUnread
            onClicked: backend.openChatTab(tabId)
            Keys.onPressed: (event) => bar.keys(event, index)
            TapHandler {
                acceptedButtons: Qt.RightButton
                onTapped: (point) => bar.openMenu(parent, parent.mapToItem(bar, point.position.x, point.position.y))
            }
            Component.onCompleted: if (current) track.positionViewAtIndex(index, ListView.Contain)
            onCurrentChanged: if (current) track.positionViewAtIndex(index, ListView.Contain)
        }
        WheelHandler {
            onWheel: (event) => {
                if (track.contentWidth > track.width)
                    track.contentX = Math.max(0, Math.min(track.contentWidth - track.width, track.contentX - event.angleDelta.y))
            }
        }
    }
    Button {
        objectName: "chatTabsAll"
        flat: true
        font.capitalization: Font.MixedCase
        text: qsTr("All %1").arg(bar.tabs.allCount) + " →"
        ToolTip.visible: hovered
        ToolTip.delay: 600
        ToolTip.text: qsTr("Show all of this bot's chats")
        onClicked: backend.showBotChats()
    }
    Button {
        objectName: "chatTabsNew"
        flat: true
        text: "+"
        font.pixelSize: 16
        Accessible.name: qsTr("Start a new chat")
        ToolTip.visible: hovered
        ToolTip.delay: 600
        ToolTip.text: qsTr("New chat")
        enabled: backend.canStartHere()
        onClicked: backend.newChatHere(backend.botProfile)
    }

    // Left, Right, Home and End move between tabs; the Menu key and Shift+F10 open a tab's menu.
    function keys(event, index) {
        const count = track.count + 1
        const at = index + 1
        let next = -1
        if (event.modifiers & (Qt.ControlModifier | Qt.AltModifier | Qt.MetaModifier)) return
        if (event.key === Qt.Key_Menu || (event.key === Qt.Key_F10 && (event.modifiers & Qt.ShiftModifier))) {
            if (index >= 0) {
                const item = track.itemAtIndex(index)
                openMenu(item, item.mapToItem(bar, 0, item.height))
            }
            event.accepted = true
            return
        }
        if (event.modifiers & Qt.ShiftModifier) return
        if (event.key === Qt.Key_Left) next = (at + count - 1) % count
        else if (event.key === Qt.Key_Right) next = (at + 1) % count
        else if (event.key === Qt.Key_Home) next = 0
        else if (event.key === Qt.Key_End) next = count - 1
        if (next < 0) return
        event.accepted = true
        if (next === 0) {
            mainTab.forceActiveFocus()
        } else {
            track.positionViewAtIndex(next - 1, ListView.Contain)
            const item = track.itemAtIndex(next - 1)
            if (item) item.forceActiveFocus()
        }
    }
    function openMenu(item, at) {
        tabMenu.tab = item
        tabMenu.x = at.x
        tabMenu.y = at.y
        tabMenu.open()
    }
    Menu {
        id: tabMenu
        objectName: "chatTabMenu"
        property var tab: null
        readonly property bool quiet: tab !== null && !tab.working && !tab.needs
        MenuItem {
            objectName: "chatTabPin"
            text: tabMenu.tab && tabMenu.tab.pinned ? qsTr("Unpin chat") : qsTr("Pin chat")
            enabled: tabMenu.quiet && backend.status === "connected"
            onTriggered: backend.setSessionPinned(backend.botProfile, tabMenu.tab.tabId, !tabMenu.tab.pinned)
        }
        MenuItem {
            objectName: "chatTabRead"
            text: tabMenu.tab && tabMenu.tab.unread ? qsTr("Mark as read") : qsTr("Mark as unread")
            enabled: tabMenu.quiet && backend.status === "connected"
            onTriggered: backend.setSessionUnread(backend.botProfile, tabMenu.tab.tabId, !tabMenu.tab.unread)
        }
        MenuSeparator {}
        MenuItem {
            objectName: "chatTabArchive"
            text: qsTr("Archive chat")
            enabled: tabMenu.quiet && backend.status === "connected"
            onTriggered: backend.setSessionArchived(backend.botProfile, tabMenu.tab.tabId, true)
        }
        MenuSeparator {}
        MenuItem {
            objectName: "chatTabRemove"
            text: qsTr("Remove from tabs")
            enabled: tabMenu.tab !== null && tabMenu.tab.removable
            onTriggered: backend.removeChatTab(tabMenu.tab.tabId)
        }
    }
}
