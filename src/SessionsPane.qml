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
    // A delete is asked about first, by the window.
    signal deleteAsked(string profile, string sessionId, string title)
    color: theme.background
    function focusSearch() { search.forceActiveFocus(); search.selectAll() }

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
            Label {
                Layout.fillWidth: true
                text: qsTr("Chats")
                font.pixelSize: 16
                font.bold: true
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
                        Image {
                            Layout.alignment: Qt.AlignHCenter
                            Layout.preferredWidth: 40
                            Layout.preferredHeight: 40
                            sourceSize: Qt.size(80, 80)
                            source: tile.head + (theme.light ? "" : "&dark=1")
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
                                    Layout.fillWidth: true
                                    text: entry.working ? qsTr("Working…") : entry.line
                                    color: theme.colors.muted
                                    font.pixelSize: 12
                                    elide: Text.ElideRight
                                }
                            }
                        }
                    }
                }
            }
        }
        Menu {
            id: botMenu
            objectName: "botMenu"
            property string profile: ""
            property bool pinned: false
            property bool hidden: false
            function show(from, x, y) {
                profile = from.profile
                pinned = from.pinned
                hidden = from.hidden
                popup(from, x, y)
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
        }

        TextField {
            id: search
            objectName: "sessionSearch"
            Layout.fillWidth: true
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

        ListView {
            id: list
            objectName: "sessionList"
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            model: backend.sessions
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar {}
            section.property: "section"
            section.delegate: Label {
                required property string section
                width: ListView.view.width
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
                objectName: "sessionRow-" + index
                width: ListView.view.width
                highlighted: current
                topPadding: 8
                bottomPadding: 8
                function showMenu(x, y) {
                    rowMenu.row = row
                    rowMenu.popup(row, x, y)
                }
                TapHandler {
                    acceptedButtons: Qt.RightButton
                    onTapped: (point) => row.showMenu(point.position.x, point.position.y)
                }
                function open() {
                    // The list may be read again as the chat opens, and this row with it.
                    const list = pane
                    if (backend.openChat(profile, sessionId))
                        list.opened()
                }
                onClicked: open()
                contentItem: ColumnLayout {
                    spacing: 2
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 6
                        Rectangle {
                            visible: row.unread
                            width: 8
                            height: 8
                            radius: 4
                            color: theme.accent
                        }
                        Label {
                            Layout.fillWidth: true
                            text: (row.pinned ? "📌 " : "") + row.title
                            font.bold: row.unread
                            elide: Text.ElideRight
                        }
                        Label {
                            text: row.time
                            color: theme.colors.muted
                            font.pixelSize: 12
                        }
                    }
                    Label {
                        Layout.fillWidth: true
                        text: row.hit ? pane.marked(row.line) : row.line
                        textFormat: row.hit ? Text.StyledText : Text.PlainText
                        color: theme.colors.muted
                        font.pixelSize: 12
                        elide: Text.ElideRight
                        maximumLineCount: row.hit ? 2 : 1
                        wrapMode: row.hit ? Text.Wrap : Text.NoWrap
                    }
                }
            }

            // What can be done to a chat: right-click its row.
            Menu {
                id: rowMenu
                objectName: "sessionMenu"
                property var row: null
                MenuItem {
                    objectName: "sessionPin"
                    text: rowMenu.row && rowMenu.row.pinned ? qsTr("Unpin") : qsTr("Pin")
                    enabled: rowMenu.row !== null && !rowMenu.row.archived
                    onTriggered: backend.setSessionPinned(rowMenu.row.profile, rowMenu.row.sessionId, !rowMenu.row.pinned)
                }
                MenuItem {
                    objectName: "sessionRename"
                    text: qsTr("Rename…")
                    onTriggered: renameDialog.ask(rowMenu.row.profile, rowMenu.row.sessionId, rowMenu.row.title)
                }
                MenuItem {
                    objectName: "sessionUnread"
                    text: rowMenu.row && rowMenu.row.unread ? qsTr("Mark as read") : qsTr("Mark as unread")
                    onTriggered: backend.setSessionUnread(rowMenu.row.profile, rowMenu.row.sessionId, !rowMenu.row.unread)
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
            nameField.forceActiveFocus()
            nameField.selectAll()
        }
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
}
