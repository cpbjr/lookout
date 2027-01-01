// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// The chats beside the bot's own (HQ's spec 02 §9 and 3x-sessions): the bot's chat at the top, a search, and the
// rest newest first in date groups. Typing searches the listed chats at once and then what was said in them.
Rectangle {
    id: pane
    objectName: "sessionsPane"
    signal opened()
    // Hidden bots are folded away until asked for, for this run.
    property bool showHiddenBots: false
    // Which side of the switch shows: "chats" or "projects".
    property string side: "chats"
    // The open project's Default Bot, or empty when New chat should ask (see ProjectList::resolvedDefaultBot).
    property string hereDefaultBot: {
        backend.projects.settingsRevision
        backend.bots.count
        backend.projects.selected
        return backend.projects.resolvedDefaultBot(backend.projects.selected)
    }
    // The sidebar's sections fold away (kept in settings.json): the pages, the bots, the group chats and the chats.
    function folded(section) { return backend.sidebarFolded.indexOf(section) >= 0 }
    component FoldHeading: AbstractButton {
        id: heading
        property string section: ""
        property string label: ""
        readonly property bool open: backend.sidebarFolded.indexOf(section) < 0
        Layout.fillWidth: true
        implicitHeight: 24
        focusPolicy: Qt.TabFocus
        Accessible.name: label
        Accessible.description: open ? qsTr("Shown. Press to fold it away.") : qsTr("Folded. Press to show it.")
        onClicked: backend.toggleSidebarSection(section)
        background: null
        contentItem: RowLayout {
            spacing: 6
            Label {
                text: heading.open ? "▾" : "▸"
                color: theme.colors.muted
                font.pixelSize: 11
            }
            Label {
                Layout.fillWidth: true
                text: heading.label
                color: heading.hovered || heading.activeFocus ? theme.accent : theme.colors.muted
                font.pixelSize: 12
                font.bold: true
            }
        }
    }
    function showSide(key) {
        side = key
        // Chats lists every chat; a project opened on the Projects side stays for when it comes back.
        if (key === "chats")
            backend.projects.clearSelection()
    }
    // A delete is asked about first, by the window.
    signal deleteAsked(string profile, string sessionId, string title)
    // So is deleting a group chat, which goes for every device.
    signal groupDeleteAsked(string roomKey, string name)
    color: theme.background
    function focusSearch() { search.forceActiveFocus(); search.selectAll() }
    // Ctrl+K's "Search what was said": the chats side, searching for `text`.
    function searchFor(text) {
        if (pane.side !== "chats")
            pane.showSide("chats")
        search.text = text
        search.forceActiveFocus()
    }

    // The match in a hit's words, marked; everything else is shown as text.
    function marked(line) {
        const escaped = line.replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/>/g, "&gt;")
        return escaped.replace(/&gt;&gt;&gt;/g, "<b>").replace(/&lt;&lt;&lt;/g, "</b>")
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
        anchors.margins: 12
        anchors.rightMargin: 13
        spacing: 8

        RowLayout {
            Layout.fillWidth: true
            // HQ's switch: Chats (the bots, group chats and every chat) or Projects (each project's chats).
            Row {
                Layout.fillWidth: true
                spacing: 4
                Repeater {
                    model: [{ key: "chats", label: qsTr("Chats") }, { key: "projects", label: qsTr("Projects") }]
                    delegate: AbstractButton {
                        id: sideButton
                        required property var modelData
                        readonly property bool chosen: pane.side === modelData.key
                        objectName: modelData.key === "chats" ? "sidebarChats" : "sidebarProjects"
                        height: 30
                        leftPadding: 12
                        rightPadding: 12
                        Accessible.name: modelData.label
                        onClicked: pane.showSide(modelData.key)
                        background: Rectangle {
                            radius: height / 2
                            color: sideButton.chosen ? Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.16) : "transparent"
                        }
                        contentItem: Label {
                            text: sideButton.modelData.label
                            font.pixelSize: 15
                            font.bold: true
                            color: sideButton.chosen ? theme.accent : theme.colors.muted
                            verticalAlignment: Text.AlignVCenter
                        }
                    }
                }
            }
            Button {
                objectName: "chatsMoreButton"
                flat: true
                focusPolicy: Qt.NoFocus
                text: "⋯"
                Accessible.name: qsTr("More")
                onClicked: chatsMenu.popup(this, 0, height)
                Menu {
                    id: chatsMenu
                    MenuItem {
                        objectName: "groupByProject"
                        text: qsTr("Group by project")
                        checkable: true
                        checked: backend.groupByProject
                        onTriggered: backend.groupByProject = checked
                    }
                    MenuItem {
                        objectName: "showArchived"
                        text: qsTr("Show archived chats")
                        checkable: true
                        checked: backend.showArchived
                        onTriggered: backend.showArchived = checked
                    }
                }
            }
            Button {
                objectName: "newChatButton"
                flat: true
                focusPolicy: Qt.NoFocus
                font.capitalization: Font.MixedCase
                text: qsTr("New chat")
                enabled: backend.status === "connected"
                ToolTip.visible: hovered
                ToolTip.text: qsTr("A new chat with %1 (Ctrl+N)").arg(backend.botName)
                onClicked: if (backend.newChat()) pane.opened()
            }
        }

        // The Chats side: places, bots and group chats, over every chat.
        Flickable {
            id: sideScroll
            objectName: "chatsSideScroll"
            Layout.fillWidth: true
            visible: pane.side === "chats"
            // Pages, bots and group chats scroll on their own once they'd take more than half the pane from the chats.
            Layout.preferredHeight: pane.folded("chats") ? contentHeight : Math.min(contentHeight, Math.max(160, pane.height * 0.55))
            Layout.maximumHeight: pane.folded("chats") ? Number.POSITIVE_INFINITY : Math.max(160, pane.height * 0.55)
            contentWidth: width
            contentHeight: chatsSide.implicitHeight
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar { policy: sideScroll.contentHeight > sideScroll.height ? ScrollBar.AsNeeded : ScrollBar.AlwaysOff }
        ColumnLayout {
            id: chatsSide
            objectName: "chatsSide"
            width: sideScroll.width
            spacing: 8
        FoldHeading {
            objectName: "foldPlaces"
            section: "places"
            label: qsTr("Pages")
        }
        ColumnLayout {
            objectName: "placesSection"
            Layout.fillWidth: true
            visible: !pane.folded("places")
            spacing: 8
        // HQ's places above the bots: Jobs, Kanban, Artifacts and Capabilities, for now.
        ItemDelegate {
            objectName: "jobsPlace"
            Layout.fillWidth: true
            highlighted: backend.jobs.shown
            enabled: backend.status === "connected" || backend.jobs.total > 0
            topPadding: 6
            bottomPadding: 6
            text: "🕑  " + qsTr("Jobs")
            onClicked: {
                const list = pane
                backend.jobs.show()
                list.opened()
            }
        }
        // Briefs: what the scheduled jobs reported, with the runs not yet opened counted.
        ItemDelegate {
            objectName: "briefsPlace"
            Layout.fillWidth: true
            highlighted: backend.briefs.shown
            enabled: backend.status === "connected" || backend.briefs.groups.length > 0
            topPadding: 6
            bottomPadding: 6
            text: "📰  " + qsTr("Briefs") + (backend.briefs.unread > 0 ? "  ·  " + backend.briefs.unread : "")
            onClicked: {
                const list = pane
                backend.briefs.show()
                list.opened()
            }
        }
        // GBrain: the bot's knowledge base, when the bot has HQ's GBrain add-on (as HQ 2 shows it).
        ItemDelegate {
            objectName: "gbrainPlace"
            Layout.fillWidth: true
            visible: backend.gbrain.available || backend.gbrain.shown
            highlighted: backend.gbrain.shown
            enabled: backend.status === "connected"
            topPadding: 6
            bottomPadding: 6
            text: "🧠  " + qsTr("GBrain")
            onClicked: {
                const list = pane
                backend.gbrain.show(backend.botProfile)
                list.opened()
            }
        }
        // Tasks and Goals, when the gateway has HQ's push add-on.
        ItemDelegate {
            objectName: "tasksPlace"
            Layout.fillWidth: true
            visible: backend.tasks.available
            highlighted: backend.tasks.shown
            topPadding: 6
            bottomPadding: 6
            text: "✓  " + qsTr("Tasks")
            onClicked: {
                const list = pane
                backend.tasks.show()
                list.opened()
            }
        }
        // Kanban, when the gateway has its plugin.
        ItemDelegate {
            objectName: "kanbanPlace"
            Layout.fillWidth: true
            visible: backend.kanban.available
            highlighted: backend.kanban.shown
            topPadding: 6
            bottomPadding: 6
            text: "▦  " + qsTr("Kanban")
            onClicked: {
                const list = pane
                backend.kanban.show()
                list.opened()
            }
        }
        // Tiles: the files, pictures and links you pinned, on pages of their own.
        ItemDelegate {
            objectName: "tilesPlace"
            Layout.fillWidth: true
            highlighted: backend.tiles.shown
            topPadding: 6
            bottomPadding: 6
            text: "▣  " + qsTr("Tiles") + (backend.tiles.count > 0 ? "  " + backend.tiles.count : "")
            onClicked: {
                const list = pane
                backend.tiles.show()
                list.opened()
            }
        }
        // What the bots made or shared, found in their recent chats.
        ItemDelegate {
            objectName: "artifactsPlace"
            Layout.fillWidth: true
            highlighted: backend.artifacts.shown
            enabled: backend.status === "connected" || backend.artifacts.total > 0
            topPadding: 6
            bottomPadding: 6
            text: "🗂  " + qsTr("Artifacts")
            onClicked: {
                const list = pane
                backend.artifacts.show()
                list.opened()
            }
        }
        // What each bot can do: its skills, tools, connectors and plugins.
        ItemDelegate {
            objectName: "capabilitiesPlace"
            Layout.fillWidth: true
            highlighted: backend.capabilities.shown
            enabled: backend.status === "connected"
            topPadding: 6
            bottomPadding: 6
            text: "🧩  " + qsTr("Capabilities")
            onClicked: {
                const list = pane
                backend.capabilities.show(backend.botProfile)
                list.opened()
            }
        }
        // The gateway, your bots' names and New Bot.
        ItemDelegate {
            objectName: "settingsPlace"
            Layout.fillWidth: true
            highlighted: backend.settings.shown
            topPadding: 6
            bottomPadding: 6
            text: "⚙  " + qsTr("Settings")
            onClicked: {
                const list = pane
                backend.settings.show()
                list.opened()
            }
        }

        }

        FoldHeading {
            objectName: "foldBots"
            section: "bots"
            label: qsTr("Bots")
            visible: backend.bots.count > 0
        }
        ColumnLayout {
            objectName: "botsSection"
            Layout.fillWidth: true
            visible: !pane.folded("bots")
            spacing: 8
        // Each bot, with its head; a press opens its own chat (HQ's Bots list): pinned bots as tiles first, then the
        // rows under their headings, hidden bots folded away at the bottom. Right-click one to pin or hide it.
        Flow {
            objectName: "botTiles"
            Layout.fillWidth: true
            spacing: 8
            Repeater {
                model: backend.bots
                delegate: ItemDelegate {
                    id: tile
                    required property int index
                    required property string profile
                    required property string name
                    required property string head
                    required property bool current
                    required property bool working
                    required property bool tile
                    required property bool pinned
                    required property bool hidden
                    required property string presence
                    required property bool presenceBrowser
                    objectName: "botTile-" + index
                    visible: tile.tile
                    width: 64
                    highlighted: current
                    padding: 4
                    onClicked: {
                        const list = pane
                        if (backend.openBot(profile))
                            list.opened()
                    }
                    TapHandler {
                        acceptedButtons: Qt.RightButton
                        onTapped: (point) => botMenu.show(tile, point.position.x, point.position.y)
                    }
                    contentItem: ColumnLayout {
                        spacing: 2
                        Item {
                            Layout.alignment: Qt.AlignHCenter
                            Layout.preferredWidth: 40
                            Layout.preferredHeight: 40
                            Image {
                                anchors.fill: parent
                                sourceSize: Qt.size(80, 80)
                                source: tile.head + (theme.light ? "" : "&dark=1")
                            }
                            // What it's doing outside its chat (spec 3x-presence): dots for its browser, a display for its computer.
                            Rectangle {
                                objectName: "botTilePresence-" + tile.index
                                visible: tile.presence.length > 0
                                anchors.right: parent.right
                                anchors.bottom: parent.bottom
                                width: 15
                                height: 15
                                radius: 7.5
                                color: theme.accent
                                Label {
                                    anchors.centerIn: parent
                                    text: tile.presenceBrowser ? "•••" : "▣"
                                    color: theme.background
                                    font.pixelSize: 8
                                    font.bold: true
                                }
                            }
                        }
                        Label {
                            Layout.fillWidth: true
                            horizontalAlignment: Text.AlignHCenter
                            text: tile.name
                            font.pixelSize: 11
                            elide: Text.ElideRight
                        }
                    }
                }
            }
        }
        Column {
            id: botColumn
            objectName: "botList"
            Layout.fillWidth: true
            spacing: 2
            Repeater {
                model: backend.bots
                delegate: Column {
                    id: entry
                    required property int index
                    required property string profile
                    required property string name
                    required property string line
                    required property string head
                    required property string section
                    required property string time
                    required property bool current
                    required property bool working
                    required property bool tile
                    required property bool pinned
                    required property bool hidden
                    required property bool first
                    required property string presence
                    required property bool presenceBrowser
                    width: botColumn.width
                    visible: !tile
                    // A heading over its first row; Hidden folds its rows away.
                    ItemDelegate {
                        objectName: entry.hidden ? "hiddenBotsHeader" : "botSection-" + entry.index
                        visible: entry.first && entry.section.length > 0
                        width: parent.width
                        topPadding: 8
                        bottomPadding: 2
                        enabled: entry.hidden
                        contentItem: Label {
                            text: entry.hidden ? qsTr("Hidden · %1").arg(backend.bots.hiddenCount) + (pane.showHiddenBots ? "  ▾" : "  ▸")
                                               : entry.section
                            color: theme.colors.muted
                            font.pixelSize: 12
                            font.bold: true
                        }
                        onClicked: pane.showHiddenBots = !pane.showHiddenBots
                    }
                    ItemDelegate {
                        id: bot
                        objectName: "botRow-" + entry.index
                        visible: !entry.hidden || pane.showHiddenBots
                        width: parent.width
                        highlighted: entry.current
                        topPadding: 6
                        bottomPadding: 6
                        onClicked: {
                            const list = pane
                            if (backend.openBot(entry.profile))
                                list.opened()
                        }
                        TapHandler {
                            acceptedButtons: Qt.RightButton
                            onTapped: (point) => botMenu.show(entry, point.position.x, point.position.y)
                        }
                        contentItem: RowLayout {
                            spacing: 10
                            Image {
                                objectName: "botHead-" + entry.index
                                Layout.preferredWidth: 32
                                Layout.preferredHeight: 32
                                sourceSize: Qt.size(64, 64)
                                source: entry.head + (theme.light ? "" : "&dark=1")
                                // While it replies, the head breathes, as HQ's does.
                                transformOrigin: Item.Bottom
                                SequentialAnimation on scale {
                                    running: entry.working
                                    loops: Animation.Infinite
                                    alwaysRunToEnd: true
                                    NumberAnimation { from: 1; to: 1.05; duration: 850; easing.type: Easing.InOutSine }
                                    NumberAnimation { from: 1.05; to: 1; duration: 850; easing.type: Easing.InOutSine }
                                }
                            }
                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 0
                                RowLayout {
                                    Layout.fillWidth: true
                                    Label {
                                        Layout.fillWidth: true
                                        text: entry.name
                                        font.bold: true
                                        elide: Text.ElideRight
                                    }
                                    Label {
                                        text: entry.time
                                        color: theme.colors.muted
                                        font.pixelSize: 12
                                    }
                                }
                                Label {
                                    objectName: "botLine-" + entry.index
                                    Layout.fillWidth: true
                                    text: entry.presence.length > 0 ? entry.presence
                                          : entry.working ? qsTr("Working…") : entry.line
                                    color: entry.presence.length > 0 || entry.working ? theme.accent : theme.colors.muted
                                    font.pixelSize: 12
                                    elide: Text.ElideRight
                                }
                            }
                        }
                    }
                }
            }
        }
        }
        // Group chats (HQ's spec 3x-groups, §7.1): rooms Hermes runs on the gateway, newest first, each with two or three
        // of its bots' heads. + makes a new one with 2 to 6 bots.
        RowLayout {
            Layout.fillWidth: true
            visible: backend.status === "connected" || backend.groups.rooms.count > 0
            FoldHeading {
                objectName: "foldGroups"
                section: "groups"
                label: qsTr("Group chats")
            }
            Button {
                objectName: "newGroupButton"
                flat: true
                focusPolicy: Qt.NoFocus
                text: "+"
                enabled: backend.status === "connected" && backend.bots.count >= 2 && !backend.groups.creating
                Accessible.name: qsTr("New group chat")
                ToolTip.visible: hovered
                ToolTip.text: backend.bots.count >= 2 ? qsTr("New group chat") : qsTr("A group chat needs at least 2 bots")
                onClicked: groupDialog.ask()
            }
        }
        Column {
            id: groupColumn
            objectName: "groupList"
            Layout.fillWidth: true
            visible: !pane.folded("groups")
            spacing: 2
            Repeater {
                model: backend.groups.rooms
                delegate: ItemDelegate {
                    id: group
                    required property int index
                    required property string roomKey
                    required property string name
                    required property string line
                    required property string time
                    required property var faces
                    required property bool unread
                    required property bool working
                    required property bool current
                    objectName: "groupRow-" + index
                    width: groupColumn.width
                    highlighted: current
                    topPadding: 6
                    bottomPadding: 6
                    onClicked: {
                        const list = pane
                        backend.closeBrowserWatch()
                        backend.groups.open(roomKey)
                        list.opened()
                    }
                    TapHandler {
                        acceptedButtons: Qt.RightButton
                        onTapped: (point) => groupMenu.show(group, point.position.x, point.position.y)
                    }
                    contentItem: RowLayout {
                        spacing: 10
                        // Two or three heads, overlapping, as HQ's group avatar.
                        Item {
                            Layout.preferredWidth: 32
                            Layout.preferredHeight: 32
                            Repeater {
                                model: group.faces.slice(0, 3)
                                delegate: Image {
                                    required property int index
                                    required property string modelData
                                    width: group.faces.length > 2 ? 18 : 22
                                    height: width
                                    x: group.faces.length > 2 ? [0, 14, 7][index] : [0, 10][index]
                                    y: group.faces.length > 2 ? [2, 2, 14][index] : [0, 10][index]
                                    sourceSize: Qt.size(44, 44)
                                    source: modelData + (theme.light ? "" : "&dark=1")
                                }
                            }
                        }
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 0
                            RowLayout {
                                Layout.fillWidth: true
                                Label {
                                    Layout.fillWidth: true
                                    text: group.name
                                    font.bold: true
                                    elide: Text.ElideRight
                                }
                                Label {
                                    text: group.time
                                    color: theme.colors.muted
                                    font.pixelSize: 12
                                }
                                Rectangle {
                                    objectName: "groupUnread-" + group.index
                                    visible: group.unread
                                    width: 8
                                    height: 8
                                    radius: 4
                                    color: theme.accent
                                }
                            }
                            Label {
                                Layout.fillWidth: true
                                text: group.line
                                color: group.working ? theme.accent : theme.colors.muted
                                font.pixelSize: 12
                                elide: Text.ElideRight
                            }
                        }
                    }
                }
            }
        }
        Menu {
            id: groupMenu
            objectName: "groupMenu"
            property string roomKey: ""
            property string name: ""
            property bool unread: false
            property bool renameNext: false
            function show(from, x, y) {
                roomKey = from.roomKey
                name = from.name
                unread = from.unread
                popup(from, x, y)
            }
            // Once the menu has closed: while it closes it puts focus back where it found it, and a
            // dialog opened before that would have its field's focus taken away again.
            onClosed: {
                if (!renameNext)
                    return
                renameNext = false
                groupRenameDialog.ask(roomKey, name)
            }
            MenuItem {
                objectName: "groupRename"
                text: qsTr("Rename…")
                onTriggered: groupMenu.renameNext = true
            }
            MenuItem {
                objectName: "groupUnread"
                text: groupMenu.unread ? qsTr("Mark as read") : qsTr("Mark as unread")
                onTriggered: backend.groups.setUnread(groupMenu.roomKey, !groupMenu.unread)
            }
            MenuItem {
                objectName: "groupDelete"
                text: qsTr("Delete group chat…")
                onTriggered: pane.groupDeleteAsked(groupMenu.roomKey, groupMenu.name)
            }
        }

        Menu {
            id: botMenu
            objectName: "botMenu"
            property string profile: ""
            property bool pinned: false
            property bool hidden: false
            property var tileMoves: []
            property var rowMoves: []
            function show(from, x, y) {
                profile = from.profile
                pinned = from.pinned
                hidden = from.hidden
                tileMoves = backend.bots.tileMoves(profile)
                rowMoves = backend.bots.rowMoves(profile)
                popup(from, x, y)
            }
            MenuItem {
                objectName: "botWatchBrowser"
                text: qsTr("Watch Browser…")
                enabled: backend.status === "connected"
                onTriggered: backend.watchBrowser(botMenu.profile)
            }
            MenuItem {
                objectName: "botScreen"
                // Named by what the screen can do, as last seen: Watch Screen, Latest Screenshots or View Screen.
                text: botMenu.opened ? backend.screen.menuTitleFor(botMenu.profile) + "…" : ""
                enabled: backend.status === "connected"
                onTriggered: backend.openScreen(botMenu.profile)
            }
            MenuItem {
                objectName: "botTerminal"
                text: qsTr("Terminal…")
                enabled: backend.status === "connected"
                onTriggered: backend.openTerminal(botMenu.profile)
            }
            MenuItem {
                objectName: "botPin"
                text: botMenu.pinned ? qsTr("Unpin") : qsTr("Pin")
                onTriggered: backend.setBotPinned(botMenu.profile, !botMenu.pinned)
            }
            MenuItem {
                objectName: "botHide"
                text: botMenu.hidden ? qsTr("Show in list") : qsTr("Hide from list")
                onTriggered: backend.setBotHidden(botMenu.profile, !botMenu.hidden)
            }
            // A pinned tile's place among the tiles, and a row's under Sort By › Manual.
            MenuSeparator {}
            MenuItem {
                objectName: "botMoveEarlier"
                text: qsTr("Move Earlier")
                height: visible ? implicitHeight : 0
                visible: botMenu.tileMoves.indexOf(-1) >= 0
                onTriggered: backend.bots.moveTile(botMenu.profile, -1)
            }
            MenuItem {
                objectName: "botMoveLater"
                text: qsTr("Move Later")
                height: visible ? implicitHeight : 0
                visible: botMenu.tileMoves.indexOf(1) >= 0
                onTriggered: backend.bots.moveTile(botMenu.profile, 1)
            }
            MenuItem {
                objectName: "botMoveUp"
                text: qsTr("Move Up")
                height: visible ? implicitHeight : 0
                visible: botMenu.rowMoves.indexOf(-1) >= 0
                onTriggered: backend.bots.moveRow(botMenu.profile, -1)
            }
            MenuItem {
                objectName: "botMoveDown"
                text: qsTr("Move Down")
                height: visible ? implicitHeight : 0
                visible: botMenu.rowMoves.indexOf(1) >= 0
                onTriggered: backend.bots.moveRow(botMenu.profile, 1)
            }
            Menu {
                objectName: "botSortMenu"
                title: qsTr("Sort Bots By")
                MenuItem {
                    objectName: "botSortRecent"
                    text: qsTr("Recent Activity")
                    checkable: true
                    checked: !backend.bots.manual
                    onTriggered: backend.bots.manual = false
                }
                MenuItem {
                    objectName: "botSortManual"
                    text: qsTr("Manual")
                    checkable: true
                    checked: backend.bots.manual
                    onTriggered: backend.bots.manual = true
                }
            }
        }

        }
        }

        // The Projects side: each project, a folder on the computer running Hermes that any bot can work in, and
        // Home, the chats in none. A press opens one: its chats, from every bot.
        RowLayout {
            Layout.fillWidth: true
            visible: pane.side === "projects" && backend.projects.selected.length === 0
            Label {
                Layout.fillWidth: true
                Layout.leftMargin: 8
                text: qsTr("All projects")
                color: theme.colors.muted
                font.pixelSize: 12
                font.bold: true
            }
            Button {
                objectName: "newProjectButton"
                flat: true
                focusPolicy: Qt.NoFocus
                text: "+"
                enabled: backend.status === "connected"
                Accessible.name: qsTr("New project…")
                ToolTip.visible: hovered
                ToolTip.text: qsTr("New project…")
                onClicked: projectDialog.ask(backend.botProfile, "")
            }
        }
        ListView {
            objectName: "projectList"
            Layout.fillWidth: true
            Layout.fillHeight: true
            visible: pane.side === "projects" && backend.projects.selected.length === 0
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            model: backend.projects.model
            ScrollBar.vertical: ScrollBar {}
            delegate: ItemDelegate {
                id: projectRow
                required property int index
                required property string key
                required property string label
                required property string root
                required property int chats
                required property bool selected
                objectName: "projectRow-" + index
                width: ListView.view.width
                highlighted: selected
                topPadding: 4
                bottomPadding: 4
                ToolTip.visible: hovered && root.length > 0
                ToolTip.text: root
                onClicked: backend.projects.select(selected ? "" : key)
                contentItem: RowLayout {
                    spacing: 8
                    Label {
                        Layout.fillWidth: true
                        text: "📁  " + projectRow.label
                        elide: Text.ElideRight
                    }
                    Label {
                        visible: projectRow.chats > 0
                        text: projectRow.chats
                        color: theme.colors.muted
                        font.pixelSize: 12
                    }
                }
            }
            // Home last: the chats in no project.
            footer: Column {
                width: ListView.view.width
                ItemDelegate {
                    objectName: "projectHome"
                    width: parent.width
                    topPadding: 4
                    bottomPadding: 4
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Chats in no project")
                    onClicked: backend.projects.select("home")
                    contentItem: RowLayout {
                        spacing: 8
                        Label {
                            Layout.fillWidth: true
                            text: "🏠  " + qsTr("Home")
                        }
                        Label {
                            visible: backend.projects.homeCount > 0
                            text: backend.projects.homeCount
                            color: theme.colors.muted
                            font.pixelSize: 12
                        }
                    }
                }
                Label {
                    objectName: "projectsEmpty"
                    width: parent.width
                    leftPadding: 8
                    topPadding: 8
                    wrapMode: Text.Wrap
                    visible: backend.projects.model.count === 0
                    text: qsTr("No projects yet. Press + to make one, or move a chat into one from its menu.")
                    color: theme.colors.muted
                    font.pixelSize: 12
                }
            }
        }

        // The open project, over its chats.
        RowLayout {
            objectName: "projectBar"
            Layout.fillWidth: true
            visible: pane.side === "projects" && backend.projects.selected.length > 0
            Button {
                objectName: "projectBarClose"
                flat: true
                focusPolicy: Qt.NoFocus
                text: "‹"
                Accessible.name: qsTr("All projects")
                ToolTip.visible: hovered
                ToolTip.text: qsTr("All projects")
                onClicked: backend.projects.clearSelection()
            }
            Label {
                objectName: "projectBarName"
                Layout.fillWidth: true
                text: backend.projects.selectedLabel
                font.bold: true
                elide: Text.ElideRight
            }
            // A new chat here, with the project's Default Bot at once, or whichever bot you pick when it asks.
            Button {
                objectName: "newChatHere"
                flat: true
                focusPolicy: Qt.NoFocus
                font.capitalization: Font.MixedCase
                text: pane.hereDefaultBot.length > 0 ? qsTr("New chat") : qsTr("New chat") + " ▾"
                enabled: backend.status === "connected" && backend.projects.selected.length > 0 && backend.canStartHere()
                ToolTip.visible: hovered
                ToolTip.text: backend.projects.selectedRoot.length > 0 ? qsTr("A new chat in %1").arg(backend.projects.selectedRoot)
                                                                       : qsTr("A new chat in no project")
                onClicked: {
                    if (pane.hereDefaultBot.length > 0) {
                        if (backend.newChatHere(pane.hereDefaultBot))
                            pane.opened()
                    } else {
                        hereMenu.popup(this, 0, height)
                    }
                }
                Menu {
                    id: hereMenu
                    objectName: "newChatHereMenu"
                    Instantiator {
                        model: backend.bots
                        delegate: MenuItem {
                            required property int index
                            required property string profile
                            required property string name
                            objectName: "newChatWith-" + index
                            text: name
                            onTriggered: if (backend.newChatHere(profile)) pane.opened()
                        }
                        onObjectAdded: (index, object) => hereMenu.insertItem(index, object)
                        onObjectRemoved: (index, object) => hereMenu.removeItem(object)
                    }
                }
            }
            // The open project's choices: settings, its Sort and its Default Bot (HQ's spec 3x-sessions §3.4).
            Button {
                objectName: "projectMoreButton"
                flat: true
                focusPolicy: Qt.NoFocus
                text: "⋯"
                Accessible.name: qsTr("Project actions")
                onClicked: projectMenu.popup(this, 0, height)
                Menu {
                    id: projectMenu
                    objectName: "projectMenu"
                    MenuItem {
                        objectName: "projectSettingsOpen"
                        text: qsTr("Project Settings…")
                        onTriggered: projectSettingsDialog.ask(backend.projects.selected)
                    }
                    Menu {
                        id: projectSortMenu
                        objectName: "projectSortMenu"
                        title: qsTr("Sort")
                        visible: backend.projects.selected !== "home"
                        enabled: visible
                        MenuItem {
                            objectName: "projectSortDate"
                            text: qsTr("By Date")
                            checkable: true
                            checked: {
                                backend.projects.settingsRevision
                                return backend.projects.sort(backend.projects.selected) === "date"
                            }
                            onTriggered: {
                                backend.projects.setSort(backend.projects.selected, "date")
                                checked = Qt.binding(() => {
                                    backend.projects.settingsRevision
                                    return backend.projects.sort(backend.projects.selected) === "date"
                                })
                            }
                        }
                        MenuItem {
                            objectName: "projectSortStatus"
                            text: qsTr("By Status")
                            checkable: true
                            checked: {
                                backend.projects.settingsRevision
                                return backend.projects.sort(backend.projects.selected) === "status"
                            }
                            onTriggered: {
                                backend.projects.setSort(backend.projects.selected, "status")
                                checked = Qt.binding(() => {
                                    backend.projects.settingsRevision
                                    return backend.projects.sort(backend.projects.selected) === "status"
                                })
                            }
                        }
                        MenuItem {
                            objectName: "projectSortNewest"
                            text: qsTr("Newest")
                            checkable: true
                            checked: {
                                backend.projects.settingsRevision
                                return backend.projects.sort(backend.projects.selected) === "newest"
                            }
                            onTriggered: {
                                backend.projects.setSort(backend.projects.selected, "newest")
                                checked = Qt.binding(() => {
                                    backend.projects.settingsRevision
                                    return backend.projects.sort(backend.projects.selected) === "newest"
                                })
                            }
                        }
                    }
                    Menu {
                        id: projectDefaultBotMenu
                        objectName: "projectDefaultBotMenu"
                        title: qsTr("Default Bot")
                        visible: backend.projects.selected !== "home"
                        enabled: visible
                        Instantiator {
                            model: {
                                backend.projects.settingsRevision
                                backend.bots.count
                                return backend.projects.botChoices()
                            }
                            delegate: MenuItem {
                                required property var modelData
                                required property int index
                                objectName: "projectDefaultBot-" + index
                                text: modelData.name
                                checkable: true
                                checked: {
                                    backend.projects.settingsRevision
                                    const chosen = backend.projects.defaultBot(backend.projects.selected)
                                    return modelData.profile === "ask" ? chosen === "ask" : chosen === modelData.profile
                                }
                                onTriggered: {
                                    backend.projects.setDefaultBot(backend.projects.selected, modelData.profile)
                                    checked = Qt.binding(() => {
                                        backend.projects.settingsRevision
                                        const chosen = backend.projects.defaultBot(backend.projects.selected)
                                        return modelData.profile === "ask" ? chosen === "ask" : chosen === modelData.profile
                                    })
                                }
                            }
                            onObjectAdded: (index, object) => projectDefaultBotMenu.insertItem(index, object)
                            onObjectRemoved: (index, object) => projectDefaultBotMenu.removeItem(object)
                        }
                    }
                }
            }
        }

        // The chats, with HQ's Sort By and Group By; pinned chats come first under any of them.
        RowLayout {
            Layout.fillWidth: true
            visible: pane.side === "chats"
            FoldHeading {
                objectName: "foldChats"
                section: "chats"
                label: qsTr("Chats")
            }
            Button {
                objectName: "chatsViewButton"
                flat: true
                focusPolicy: Qt.NoFocus
                text: "⇅"
                Accessible.name: qsTr("Sort and group chats")
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Sort and group chats")
                onClicked: viewMenu.popup(this, 0, height)
                Menu {
                    id: viewMenu
                    objectName: "chatsViewMenu"
                    Menu {
                        id: sortMenu
                        objectName: "chatsSortMenu"
                        title: qsTr("Sort By")
                        Instantiator {
                            model: [{ key: "updated", label: qsTr("Updated") }, { key: "created", label: qsTr("Created") },
                                    { key: "status", label: qsTr("Status") }, { key: "manual", label: qsTr("Manual") }]
                            delegate: MenuItem {
                                required property var modelData
                                objectName: "chatsSort-" + modelData.key
                                text: modelData.label
                                checkable: true
                                checked: backend.chatsSort === modelData.key
                                onTriggered: {
                                    backend.chatsSort = modelData.key
                                    checked = Qt.binding(() => backend.chatsSort === modelData.key)
                                }
                            }
                            onObjectAdded: (index, object) => sortMenu.insertItem(index, object)
                            onObjectRemoved: (index, object) => sortMenu.removeItem(object)
                        }
                    }
                    Menu {
                        id: groupMenuBy
                        objectName: "chatsGroupMenu"
                        title: qsTr("Group By")
                        Instantiator {
                            model: [{ key: "date", label: qsTr("Recent") }, { key: "bot", label: qsTr("Bot") },
                                    { key: "project", label: qsTr("Project") }, { key: "status", label: qsTr("Status") },
                                    { key: "flat", label: qsTr("Flat list") }]
                            delegate: MenuItem {
                                required property var modelData
                                objectName: "chatsGroup-" + modelData.key
                                text: modelData.label
                                checkable: true
                                checked: backend.chatsGroup === modelData.key
                                onTriggered: {
                                    backend.chatsGroup = modelData.key
                                    checked = Qt.binding(() => backend.chatsGroup === modelData.key)
                                }
                            }
                            onObjectAdded: (index, object) => groupMenuBy.insertItem(index, object)
                            onObjectRemoved: (index, object) => groupMenuBy.removeItem(object)
                        }
                    }
                    MenuSeparator {}
                    MenuItem {
                        objectName: "chatsShowArchived"
                        text: qsTr("Show archived chats")
                        checkable: true
                        checked: backend.showArchived
                        onTriggered: backend.showArchived = checked
                    }
                }
            }
        }

        TextField {
            id: search
            objectName: "sessionSearch"
            Layout.fillWidth: true
            visible: (pane.side === "chats" && !pane.folded("chats")) || backend.projects.selected.length > 0
            placeholderText: qsTr("Search chats")
            selectByMouse: true
            onTextChanged: searchSoon.restart()
            Keys.onEscapePressed: (event) => {
                if (text.length > 0) {
                    clear()
                    event.accepted = true
                } else {
                    event.accepted = false
                }
            }
            // Enter opens the first match.
            onAccepted: if (list.count > 0) list.itemAtIndex(0).open()
            Timer {
                id: searchSoon
                interval: 250
                onTriggered: backend.searchSessions(search.text)
            }
        }

        // Bot chips (HQ's spec 3x-sessions §7): only this bot's chats, with All first. Shown with two or more bots.
        Flickable {
            objectName: "sessionBotChips"
            Layout.fillWidth: true
            Layout.preferredHeight: 54
            visible: pane.side === "chats" && !pane.folded("chats") && (backend.bots.count - backend.bots.hiddenCount) >= 2
            contentWidth: chipRow.width
            contentHeight: height
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            Row {
                id: chipRow
                spacing: 10
                AbstractButton {
                    id: allChip
                    objectName: "sessionBotChipAll"
                    readonly property bool chosen: backend.sessionBotFilter.length === 0
                    width: 54
                    height: 52
                    padding: 2
                    onClicked: backend.sessionBotFilter = ""
                    background: null
                    contentItem: ColumnLayout {
                        spacing: 2
                        Rectangle {
                            Layout.alignment: Qt.AlignHCenter
                            Layout.preferredWidth: 34
                            Layout.preferredHeight: 34
                            radius: 17
                            color: theme.colors.selection
                            border.width: allChip.chosen ? 2 : 0
                            border.color: theme.accent
                            Label {
                                anchors.centerIn: parent
                                text: "▦"
                                font.pixelSize: 16
                                color: allChip.chosen ? theme.accent : theme.colors.muted
                            }
                        }
                        Label {
                            Layout.alignment: Qt.AlignHCenter
                            Layout.fillWidth: true
                            text: qsTr("All")
                            horizontalAlignment: Text.AlignHCenter
                            font.pixelSize: 10
                            font.bold: allChip.chosen
                            color: allChip.chosen ? theme.foreground : theme.colors.muted
                            elide: Text.ElideRight
                        }
                    }
                }
                Repeater {
                    model: backend.bots
                    delegate: AbstractButton {
                        id: chip
                        required property string profile
                        required property string name
                        required property string head
                        required property bool hidden
                        readonly property bool chosen: backend.sessionBotFilter === profile
                        objectName: "sessionBotChip-" + profile
                        visible: !hidden
                        width: 56
                        height: 52
                        padding: 2
                        onClicked: backend.sessionBotFilter = chosen ? "" : profile
                        background: null
                        contentItem: ColumnLayout {
                            spacing: 2
                            Rectangle {
                                Layout.alignment: Qt.AlignHCenter
                                Layout.preferredWidth: 34
                                Layout.preferredHeight: 34
                                radius: 17
                                color: "transparent"
                                border.width: chip.chosen ? 2 : 0
                                border.color: theme.accent
                                Image {
                                    anchors.centerIn: parent
                                    width: 28
                                    height: 28
                                    sourceSize: Qt.size(56, 56)
                                    source: chip.head + (theme.light ? "" : "&dark=1")
                                }
                            }
                            Label {
                                Layout.alignment: Qt.AlignHCenter
                                Layout.fillWidth: true
                                text: chip.name
                                horizontalAlignment: Text.AlignHCenter
                                font.pixelSize: 10
                                font.bold: chip.chosen
                                color: chip.chosen ? theme.foreground : theme.colors.muted
                                elide: Text.ElideRight
                            }
                        }
                    }
                }
            }
        }

        // A coding project's chats at a glance: how many need you, are ready for review, are at work and are done.
        Flow {
            objectName: "projectPipeline"
            Layout.fillWidth: true
            visible: backend.projects.selected.length > 0 && backend.pipeline.length > 0
            spacing: 6
            Repeater {
                model: backend.pipeline
                delegate: Button {
                    required property var modelData
                    required property int index
                    objectName: "projectPipeline-" + index
                    flat: true
                    enabled: modelData.count > 0
                    font.pixelSize: 11
                    text: modelData.title + " " + modelData.count
                    onClicked: backend.projects.setSort(backend.projects.selected, "status")
                }
            }
        }

        ListView {
            id: list
            objectName: "sessionList"
            Layout.fillWidth: true
            visible: (pane.side === "chats" && !pane.folded("chats")) || backend.projects.selected.length > 0
            Layout.fillHeight: true
            clip: true
            model: backend.sessions
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar {}
            section.property: "section"
            section.delegate: Label {
                required property string section
                width: ListView.view.width
                // A flat run (a project's Sort: Newest) has no heading.
                visible: section.length > 0
                height: visible ? implicitHeight : 0
                topPadding: 12
                bottomPadding: 4
                text: section
                color: theme.colors.muted
                font.pixelSize: 12
                font.bold: true
            }
            delegate: ItemDelegate {
                id: row
                required property int index
                required property string sessionId
                required property string profile
                required property string title
                required property string line
                required property string time
                required property bool unread
                required property bool pinned
                required property bool current
                required property bool hit
                required property bool archived
                required property bool more
                required property int moreCount
                required property string section
                required property string pr
                required property string prWords
                required property string color
                required property int colorIndex
                objectName: row.more ? "sessionShowMore-" + index : "sessionRow-" + index
                width: ListView.view.width
                highlighted: current
                topPadding: 8
                bottomPadding: 8
                function showMenu(x, y) {
                    if (row.more)
                        return
                    rowMenu.row = row
                    rowMenu.moves = backend.sessions.rowMoves(profile, sessionId)
                    moveMenu.targets = backend.projects.targets(profile, sessionId)
                    rowMenu.popup(row, x, y)
                }
                TapHandler {
                    acceptedButtons: Qt.RightButton
                    onTapped: (point) => row.showMenu(point.position.x, point.position.y)
                }
                function open() {
                    if (row.more) {
                        // "Show N more" opens the project's group; "Show less" closes it again.
                        if (row.moreCount === 0)
                            backend.showLessInGroup(section)
                        else
                            backend.showMoreInGroup(section)
                        return
                    }
                    // The list may be read again as the chat opens, and this row with it.
                    const list = pane
                    if (backend.openChat(profile, sessionId))
                        list.opened()
                }
                onClicked: open()
                contentItem: ColumnLayout {
                    spacing: 2
                    RowLayout {
                        visible: !row.more
                        Layout.fillWidth: true
                        spacing: 6
                        Rectangle {
                            visible: row.unread
                            width: 8
                            height: 8
                            radius: 4
                            color: theme.accent
                        }
                        // Its colour, as you picked it in More › Color (HQ's swatches).
                        Rectangle {
                            objectName: "sessionSwatch-" + row.index
                            visible: row.color.length > 0
                            width: 4
                            Layout.preferredHeight: 14
                            radius: 2
                            color: row.color.length > 0 ? row.color : "transparent"
                        }
                        Label {
                            Layout.fillWidth: true
                            text: (row.pinned ? "📌 " : "") + row.title
                            font.bold: row.unread
                            elide: Text.ElideRight
                        }
                        // Its pull request, as the push add-on reads it from GitHub.
                        Label {
                            objectName: "sessionPr-" + row.index
                            visible: row.pr.length > 0
                            text: row.pr
                            font.pixelSize: 11
                            color: row.pr.indexOf("✗") >= 0 ? theme.colors.red : row.pr.indexOf("✓") >= 0 ? theme.colors.green : theme.colors.muted
                            HoverHandler { id: prHover }
                            ToolTip.visible: prHover.hovered && row.prWords.length > 0
                            ToolTip.text: row.prWords
                        }
                        Label {
                            text: row.time
                            color: theme.colors.muted
                            font.pixelSize: 12
                        }
                    }
                    Label {
                        Layout.fillWidth: true
                        visible: !row.more
                        text: row.hit ? pane.marked(row.line) : row.line
                        textFormat: row.hit ? Text.StyledText : Text.PlainText
                        color: theme.colors.muted
                        font.pixelSize: 12
                        elide: Text.ElideRight
                        maximumLineCount: row.hit ? 2 : 1
                        wrapMode: row.hit ? Text.Wrap : Text.NoWrap
                    }
                    Label {
                        Layout.fillWidth: true
                        visible: row.more
                        text: row.title
                        color: theme.accent
                        font.pixelSize: 12
                        font.bold: true
                    }
                }
            }

            // What can be done to a chat: right-click its row.
            Menu {
                id: rowMenu
                objectName: "sessionMenu"
                property var row: null
                property var moves: []
                property bool renameNext: false
                onClosed: {
                    if (!renameNext)
                        return
                    renameNext = false
                    if (row)
                        renameDialog.ask(row.profile, row.sessionId, row.title)
                }
                // HQ's chat tabs: this chat in its bot's strip, and on show.
                MenuItem {
                    objectName: "sessionOpenInTab"
                    text: qsTr("Open in New Tab")
                    enabled: rowMenu.row !== null && !rowMenu.row.archived && backend.status === "connected"
                    onTriggered: backend.openInNewTab(rowMenu.row.profile, rowMenu.row.sessionId)
                }
                MenuSeparator {}
                MenuItem {
                    objectName: "sessionPin"
                    text: rowMenu.row && rowMenu.row.pinned
                          ? qsTr("Unpin")
                          : (backend.projects.selected.length > 0 && backend.projects.pinsLocal(backend.projects.selected)
                             ? qsTr("Pin in Project") : qsTr("Pin"))
                    enabled: rowMenu.row !== null && !rowMenu.row.archived
                    onTriggered: backend.setSessionPinned(rowMenu.row.profile, rowMenu.row.sessionId, !rowMenu.row.pinned)
                }
                MenuItem {
                    objectName: "sessionRename"
                    text: qsTr("Rename…")
                    onTriggered: rowMenu.renameNext = true
                }
                MenuItem {
                    objectName: "sessionUnread"
                    text: rowMenu.row && rowMenu.row.unread ? qsTr("Mark as read") : qsTr("Mark as unread")
                    onTriggered: backend.setSessionUnread(rowMenu.row.profile, rowMenu.row.sessionId, !rowMenu.row.unread)
                }
                // Sort Chats By › Manual: a chat's place in its group.
                MenuItem {
                    objectName: "sessionMoveUp"
                    text: qsTr("Move Up")
                    height: visible ? implicitHeight : 0
                    visible: rowMenu.moves.indexOf(-1) >= 0
                    onTriggered: backend.sessions.moveRow(rowMenu.row.profile, rowMenu.row.sessionId, -1)
                }
                MenuItem {
                    objectName: "sessionMoveDown"
                    text: qsTr("Move Down")
                    height: visible ? implicitHeight : 0
                    visible: rowMenu.moves.indexOf(1) >= 0
                    onTriggered: backend.sessions.moveRow(rowMenu.row.profile, rowMenu.row.sessionId, 1)
                }
                Menu {
                    objectName: "sessionSortMenu"
                    title: qsTr("Sort Chats By")
                    MenuItem {
                        objectName: "sessionSortRecent"
                        text: qsTr("Recent Activity")
                        checkable: true
                        checked: !backend.chatsManual
                        onTriggered: backend.chatsManual = false
                    }
                    MenuItem {
                        objectName: "sessionSortManual"
                        text: qsTr("Manual")
                        checkable: true
                        checked: backend.chatsManual
                        onTriggered: backend.chatsManual = true
                    }
                }
                Menu {
                    id: colorMenu
                    objectName: "sessionColorMenu"
                    title: qsTr("Color")
                    Instantiator {
                        model: backend.chatColorNames()
                        delegate: MenuItem {
                            objectName: "sessionColor-" + index
                            text: modelData
                            checkable: true
                            checked: rowMenu.row !== null && rowMenu.row.colorIndex === index
                            onTriggered: backend.setSessionColor(rowMenu.row.profile, rowMenu.row.sessionId, index)
                        }
                        onObjectAdded: (index, object) => colorMenu.insertItem(index, object)
                        onObjectRemoved: (index, object) => colorMenu.removeItem(object)
                    }
                    MenuSeparator {}
                    MenuItem {
                        objectName: "sessionNoColor"
                        text: qsTr("No Color")
                        enabled: rowMenu.row !== null && rowMenu.row.colorIndex >= 0
                        onTriggered: backend.setSessionColor(rowMenu.row.profile, rowMenu.row.sessionId, -1)
                    }
                }
                Menu {
                    id: moveMenu
                    objectName: "sessionMoveTo"
                    title: qsTr("Move to project")
                    property var targets: []
                    Instantiator {
                        model: moveMenu.targets
                        delegate: MenuItem {
                            objectName: "sessionMove-" + index
                            text: modelData.label
                            checkable: true
                            checked: modelData.current
                            onTriggered: {
                                checked = Qt.binding(() => modelData.current)
                                if (!modelData.current)
                                    moveDialog.ask(rowMenu.row.profile, rowMenu.row.sessionId, modelData.key)
                            }
                        }
                        onObjectAdded: (index, object) => moveMenu.insertItem(index, object)
                        onObjectRemoved: (index, object) => moveMenu.removeItem(object)
                    }
                    MenuSeparator {}
                    MenuItem {
                        objectName: "sessionNewProject"
                        text: qsTr("New project…")
                        onTriggered: projectDialog.ask(rowMenu.row.profile, rowMenu.row.sessionId)
                    }
                }
                MenuSeparator {}
                MenuItem {
                    objectName: "sessionFiles"
                    text: qsTr("Files")
                    enabled: rowMenu.row !== null && backend.status === "connected"
                    onTriggered: backend.openChatFiles(rowMenu.row.profile, rowMenu.row.sessionId, "files")
                }
                MenuItem {
                    objectName: "sessionChanges"
                    text: qsTr("Changes")
                    enabled: rowMenu.row !== null && backend.status === "connected"
                    onTriggered: backend.openChatFiles(rowMenu.row.profile, rowMenu.row.sessionId, "review")
                }
                MenuSeparator {}
                MenuItem {
                    objectName: "sessionReadReplies"
                    // One switch for every chat (spec 3x-talk, §7.3).
                    text: qsTr("Read Replies Aloud")
                    checkable: true
                    checked: backend.readRepliesAloud
                    onTriggered: backend.readRepliesAloud = !backend.readRepliesAloud
                }
                MenuItem {
                    objectName: "sessionArchive"
                    text: rowMenu.row && rowMenu.row.archived ? qsTr("Unarchive") : qsTr("Archive")
                    onTriggered: backend.setSessionArchived(rowMenu.row.profile, rowMenu.row.sessionId, !rowMenu.row.archived)
                }
                MenuSeparator {}
                MenuItem {
                    objectName: "sessionDelete"
                    text: qsTr("Delete…")
                    onTriggered: pane.deleteAsked(rowMenu.row.profile, rowMenu.row.sessionId, rowMenu.row.title)
                }
            }

            Label {
                objectName: "sessionsEmpty"
                anchors.centerIn: parent
                width: parent.width - 16
                visible: list.count === 0 && !backend.sessionsLoading
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                color: theme.colors.muted
                text: backend.sessionsError.length > 0 ? backend.sessionsError
                    : backend.sessionQuery.length > 0 ? qsTr("No chats match “%1”.").arg(backend.sessionQuery)
                    : qsTr("Chats you start show here.")
            }
        }

        Button {
            objectName: "sessionsRetry"
            Layout.alignment: Qt.AlignHCenter
            visible: backend.sessionsError.length > 0
            flat: true
            font.capitalization: Font.MixedCase
            text: qsTr("Try Again")
            onClicked: backend.loadSessions()
        }
    }

    // New project: a name, and the folder on the computer running Hermes (made under ~/Projects when left empty).
    Dialog {
        id: projectDialog
        objectName: "projectDialog"
        property string profile: ""
        property string chatId: ""
        function ask(profile, chatId) {
            projectDialog.profile = profile
            projectDialog.chatId = chatId
            projectName.text = ""
            projectFolder.text = ""
            backend.projects.clearCreateError()
            open()
        }
        onOpened: projectName.forceActiveFocus()
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        title: qsTr("New project")
        background: Rectangle {
            color: theme.background
            border.color: theme.colors.selection
            radius: theme.radius
        }
        Connections {
            target: backend.projects
            function onCreated(profile, key, chatId) {
                if (!projectDialog.visible)
                    return
                projectDialog.close()
                if (chatId.length > 0)
                    moveDialog.ask(profile, chatId, key)
            }
        }
        contentItem: ColumnLayout {
            spacing: 8
            Label {
                Layout.preferredWidth: 340
                wrapMode: Text.Wrap
                text: qsTr("A project holds the chats in its folder on the computer running Hermes.")
                color: theme.colors.muted
            }
            TextField {
                id: projectName
                objectName: "projectName"
                Layout.fillWidth: true
                placeholderText: qsTr("Name")
                selectByMouse: true
                onAccepted: projectFolder.forceActiveFocus()
            }
            TextField {
                id: projectFolder
                objectName: "projectFolder"
                Layout.fillWidth: true
                placeholderText: qsTr("Folder, like ~/Projects/site (optional)")
                selectByMouse: true
                onAccepted: projectCreate.clicked()
            }
            Label {
                objectName: "projectError"
                Layout.preferredWidth: 340
                visible: backend.projects.createError.length > 0
                wrapMode: Text.Wrap
                text: backend.projects.createError
                color: theme.colors.red
            }
            RowLayout {
                Layout.alignment: Qt.AlignRight
                Button {
                    flat: true
                    font.capitalization: Font.MixedCase
                    text: qsTr("Cancel")
                    onClicked: projectDialog.close()
                }
                Button {
                    id: projectCreate
                    objectName: "projectCreate"
                    font.capitalization: Font.MixedCase
                    text: backend.projects.creating ? qsTr("Creating…") : qsTr("Create")
                    enabled: projectName.text.trim().length > 0 && !backend.projects.creating
                    onClicked: backend.projects.create(projectDialog.profile, projectName.text, projectFolder.text, projectDialog.chatId)
                }
            }
        }
    }
    // A project's own choices (HQ's spec 3x-sessions §3.4): kept as you press, no Save.
    Dialog {
        id: projectSettingsDialog
        objectName: "projectSettingsDialog"
        width: 420
        property string key: ""
        function ask(key) {
            projectSettingsDialog.key = key
            open()
        }
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        title: qsTr("Project Settings")
        background: Rectangle {
            color: theme.background
            border.color: theme.colors.selection
            radius: theme.radius
        }
        contentItem: ColumnLayout {
            spacing: 8
            Label {
                objectName: "projectSettingsName"
                font.bold: true
                text: backend.projects.selectedLabel
            }
            Label {
                objectName: "projectSettingsRoot"
                visible: backend.projects.selectedRoot.length > 0
                color: theme.colors.muted
                font.pixelSize: 12
                text: backend.projects.selectedRoot
            }
            Label { text: qsTr("Chats"); font.bold: true; Layout.topMargin: 6 }
            CheckBox {
                objectName: "projectSettingPinsLocal"
                text: qsTr("Pins Stay in Project")
                checked: {
                    backend.projects.settingsRevision
                    return backend.projects.pinsLocal(projectSettingsDialog.key)
                }
                onToggled: {
                    const want = checked
                    backend.projects.setPinsLocal(projectSettingsDialog.key, want)
                    checked = Qt.binding(() => {
                        backend.projects.settingsRevision
                        return backend.projects.pinsLocal(projectSettingsDialog.key)
                    })
                }
            }
            Label {
                Layout.preferredWidth: 360
                wrapMode: Text.Wrap
                color: theme.colors.muted
                font.pixelSize: 12
                text: qsTr("Pinning a chat on this page pins it here only.")
            }
            CheckBox {
                objectName: "projectSettingKeepChats"
                visible: projectSettingsDialog.key !== "home"
                text: qsTr("Keep Chats in This Project")
                checked: {
                    backend.projects.settingsRevision
                    return backend.projects.keepChats(projectSettingsDialog.key)
                }
                onToggled: {
                    const want = checked
                    backend.projects.setKeepChats(projectSettingsDialog.key, want)
                    checked = Qt.binding(() => {
                        backend.projects.settingsRevision
                        return backend.projects.keepChats(projectSettingsDialog.key)
                    })
                }
            }
            Label {
                visible: projectSettingsDialog.key !== "home"
                Layout.preferredWidth: 360
                wrapMode: Text.Wrap
                color: theme.colors.muted
                font.pixelSize: 12
                text: qsTr("Its chats leave the Chats list. They still show here.")
            }
            RowLayout {
                visible: projectSettingsDialog.key !== "home"
                spacing: 8
                Label { text: qsTr("Sort") }
                ComboBox {
                    objectName: "projectSettingSort"
                    Layout.fillWidth: true
                    textRole: "label"
                    valueRole: "key"
                    model: [{ key: "date", label: qsTr("By Date") }, { key: "newest", label: qsTr("Newest") },
                            { key: "status", label: qsTr("By Status") }]
                    readonly property var keys: ["date", "newest", "status"]
                    currentIndex: {
                        backend.projects.settingsRevision
                        return Math.max(0, keys.indexOf(backend.projects.sort(projectSettingsDialog.key)))
                    }
                    onActivated: (index) => {
                        backend.projects.setSort(projectSettingsDialog.key, keys[index])
                        currentIndex = Qt.binding(() => {
                            backend.projects.settingsRevision
                            return Math.max(0, keys.indexOf(backend.projects.sort(projectSettingsDialog.key)))
                        })
                    }
                }
            }
            Label {
                visible: projectSettingsDialog.key !== "home"
                text: qsTr("Default Bot")
                font.bold: true
                Layout.topMargin: 6
            }
            Flow {
                visible: projectSettingsDialog.key !== "home"
                Layout.fillWidth: true
                spacing: 6
                Repeater {
                    model: {
                        backend.projects.settingsRevision
                        backend.bots.count
                        return backend.projects.botChoices()
                    }
                    delegate: Button {
                        required property var modelData
                        required property int index
                        objectName: "projectSettingBot-" + index
                        flat: true
                        checkable: true
                        font.capitalization: Font.MixedCase
                        text: modelData.name
                        checked: {
                            backend.projects.settingsRevision
                            const chosen = backend.projects.defaultBot(projectSettingsDialog.key)
                            return modelData.profile === "ask" ? chosen === "ask" : chosen === modelData.profile
                        }
                        onClicked: {
                            backend.projects.setDefaultBot(projectSettingsDialog.key, modelData.profile)
                            checked = Qt.binding(() => {
                                backend.projects.settingsRevision
                                const chosen = backend.projects.defaultBot(projectSettingsDialog.key)
                                return modelData.profile === "ask" ? chosen === "ask" : chosen === modelData.profile
                            })
                        }
                    }
                }
            }
            RowLayout {
                Layout.alignment: Qt.AlignRight
                Layout.topMargin: 8
                Button {
                    objectName: "projectSettingsClose"
                    flat: true
                    font.capitalization: Font.MixedCase
                    text: qsTr("Close")
                    onClicked: projectSettingsDialog.close()
                }
            }
        }
    }
    // Before a chat moves: from where, to where, and what that means.
    Dialog {
        id: moveDialog
        objectName: "moveDialog"
        property string profile: ""
        property string chatId: ""
        property string key: ""
        property var question: ({})
        function ask(profile, chatId, key) {
            moveDialog.profile = profile
            moveDialog.chatId = chatId
            moveDialog.key = key
            moveDialog.question = backend.projects.moveQuestion(profile, chatId, key)
            if (moveDialog.question.title !== undefined)
                open()
        }
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        title: moveDialog.question.title || ""
        background: Rectangle {
            color: theme.background
            border.color: theme.colors.selection
            radius: theme.radius
        }
        contentItem: ColumnLayout {
            spacing: 12
            Label {
                objectName: "moveMessage"
                Layout.preferredWidth: 380
                wrapMode: Text.Wrap
                text: moveDialog.question.message || ""
            }
            RowLayout {
                Layout.alignment: Qt.AlignRight
                Button {
                    flat: true
                    font.capitalization: Font.MixedCase
                    text: qsTr("Cancel")
                    onClicked: moveDialog.close()
                }
                Button {
                    objectName: "moveConfirm"
                    font.capitalization: Font.MixedCase
                    text: qsTr("Move")
                    onClicked: {
                        moveDialog.close()
                        backend.projects.move(moveDialog.profile, moveDialog.chatId, moveDialog.key)
                    }
                }
            }
        }
    }

    Dialog {
        id: renameDialog
        objectName: "renameDialog"
        property string profile: ""
        property string sessionId: ""
        function ask(profile, sessionId, title) {
            renameDialog.profile = profile
            renameDialog.sessionId = sessionId
            nameField.text = title
            open()
        }
        function takeFocus(left) {
            nameField.forceActiveFocus()
            nameField.selectAll()
            if (!nameField.activeFocus && left > 0)
                Qt.callLater(() => takeFocus(left - 1))
        }
        onOpened: takeFocus(8)
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        title: qsTr("Rename chat")
        standardButtons: Dialog.Cancel | Dialog.Save
        TextField {
            id: nameField
            objectName: "renameField"
            width: 320
            selectByMouse: true
            onAccepted: renameDialog.accept()
        }
        onAccepted: backend.renameSession(profile, sessionId, nameField.text)
    }
    Dialog {
        id: groupRenameDialog
        objectName: "groupRenameDialog"
        property string roomKey: ""
        function ask(roomKey, name) {
            groupRenameDialog.roomKey = roomKey
            groupNameField.text = name
            open()
        }
        // The menu that opened this has only just let go of the keyboard, and a dialog that takes focus
        // while another window still holds it loses it again; keep asking for a few turns until it sticks.
        function takeFocus(left) {
            groupNameField.forceActiveFocus()
            groupNameField.selectAll()
            if (!groupNameField.activeFocus && left > 0)
                Qt.callLater(() => takeFocus(left - 1))
        }
        onOpened: takeFocus(8)
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        title: qsTr("Rename group chat")
        background: Rectangle {
            color: theme.background
            border.color: theme.colors.selection
            radius: theme.radius
        }
        standardButtons: Dialog.Cancel | Dialog.Save
        TextField {
            id: groupNameField
            objectName: "groupRenameField"
            width: 320
            maximumLength: 64
            selectByMouse: true
            onAccepted: groupRenameDialog.accept()
        }
        onAccepted: backend.groups.rename(roomKey, groupNameField.text)
    }

    // New group chat: a name and 2 to 6 bots. Hermes runs it on the gateway, so it shows on every device.
    Dialog {
        id: groupDialog
        objectName: "groupDialog"
        property var picked: []
        function ask() {
            picked = []
            newGroupName.text = ""
            open()
            newGroupName.forceActiveFocus()
        }
        function toggle(profile, on) {
            const next = picked.filter(p => p !== profile)
            if (on)
                next.push(profile)
            picked = next
        }
        readonly property bool ready: newGroupName.text.trim().length > 0 && picked.length >= 2 && picked.length <= 6
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        title: qsTr("New group chat")
        background: Rectangle {
            color: theme.background
            border.color: theme.colors.selection
            radius: theme.radius
        }
        width: 400
        footer: DialogButtonBox {
            Button {
                text: qsTr("Cancel")
                flat: true
                font.capitalization: Font.MixedCase
                DialogButtonBox.buttonRole: DialogButtonBox.RejectRole
            }
            AccentButton {
                objectName: "groupCreate"
                text: qsTr("Create")
                enabled: groupDialog.ready
                DialogButtonBox.buttonRole: DialogButtonBox.AcceptRole
            }
        }
        ColumnLayout {
            width: groupDialog.availableWidth
            spacing: 4
            TextField {
                id: newGroupName
                objectName: "groupNameField"
                Layout.fillWidth: true
                maximumLength: 64
                placeholderText: qsTr("Name")
                selectByMouse: true
                onAccepted: if (groupDialog.ready) groupDialog.accept()
            }
            Label {
                text: qsTr("Pick 2 to 6 bots")
                color: theme.colors.muted
                font.pixelSize: 12
            }
            Repeater {
                model: backend.bots
                delegate: CheckBox {
                    required property int index
                    required property string profile
                    required property string name
                    required property string head
                    objectName: "groupPick-" + index
                    text: name
                    checked: groupDialog.picked.indexOf(profile) >= 0
                    enabled: checked || groupDialog.picked.length < 6
                    onToggled: groupDialog.toggle(profile, checked)
                }
            }
        }
        onAccepted: if (ready) backend.groups.create(newGroupName.text, picked)
    }
}
