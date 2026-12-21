// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// The Kanban page (HQ's spec 1x-pages §4): a board's tasks by status. The board button picks the board, the chips pick
// the status, and a task's menu (right-click or its ⋯) moves, assigns, archives or deletes it. Delete is asked
// about first; Archive can be undone for a few seconds.
Item {
    id: page
    objectName: "kanbanView"
    readonly property var kanban: backend.kanban
    readonly property bool searching: kanban.search.trim().length > 0

    function tone(status) {
        switch (status) {
        case "blocked": return theme.colors.red
        case "scheduled": return theme.colors.magenta
        case "ready": return theme.colors.blue
        case "running": return theme.colors.green
        case "review": return theme.colors.orange
        case "todo": return theme.foreground
        default: return theme.colors.muted
        }
    }
    function askDelete(id) {
        deleteDialog.taskId = id
        deleteDialog.open()
    }

    // A task's menu: the usual next step, Move To, Assign To, then Archive (Done only) and Delete.
    Menu {
        id: taskMenu
        objectName: "kanbanMenu"
        property var info: ({})
        function show(from, id, x, y) {
            info = kanban.menuFor(id)
            if (info.id === undefined)
                return
            popup(from, x, y)
        }
        MenuItem {
            objectName: "kanbanQuick"
            visible: !!taskMenu.info.quick
            height: visible ? implicitHeight : 0
            text: taskMenu.info.quick ? taskMenu.info.quick.label : ""
            onTriggered: kanban.move(taskMenu.info.id, taskMenu.info.quick.to)
        }
        Menu {
            id: moveMenu
            objectName: "kanbanMoveTo"
            title: qsTr("Move To")
            Instantiator {
                model: taskMenu.info.targets || []
                delegate: MenuItem {
                    objectName: "kanbanMove-" + modelData.status
                    text: modelData.label
                    onTriggered: kanban.move(taskMenu.info.id, modelData.status)
                }
                onObjectAdded: (index, object) => moveMenu.insertItem(index, object)
                onObjectRemoved: (index, object) => moveMenu.removeItem(object)
            }
        }
        Menu {
            id: assignMenu
            objectName: "kanbanAssignTo"
            title: qsTr("Assign To")
            Instantiator {
                model: kanban.profiles
                delegate: MenuItem {
                    objectName: "kanbanAssign-" + modelData.profile
                    text: modelData.name
                    checkable: true
                    checked: taskMenu.info.assignee === modelData.profile
                    onTriggered: kanban.assign(taskMenu.info.id, modelData.profile)
                }
                onObjectAdded: (index, object) => assignMenu.insertItem(index, object)
                onObjectRemoved: (index, object) => assignMenu.removeItem(object)
            }
        }
        MenuSeparator {}
        MenuItem {
            objectName: "kanbanArchive"
            visible: !!taskMenu.info.done
            height: visible ? implicitHeight : 0
            text: qsTr("Archive")
            onTriggered: kanban.archive(taskMenu.info.id)
        }
        MenuItem {
            objectName: "kanbanDelete"
            text: qsTr("Delete Task…")
            onTriggered: page.askDelete(taskMenu.info.id)
        }
    }

    Dialog {
        id: deleteDialog
        objectName: "kanbanDeleteDialog"
        property string taskId: ""
        title: qsTr("Delete This Task?")
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        width: Math.min(page.width, 420)
        background: Rectangle {
            color: theme.background
            border.color: theme.colors.selection
            radius: theme.radius
        }
        Label {
            width: parent.width
            text: deleteDialog.taskId.length > 0 ? kanban.deleteMessage(deleteDialog.taskId) : ""
            wrapMode: Text.Wrap
        }
        footer: DialogButtonBox {
            Button {
                text: qsTr("Cancel")
                flat: true
                font.capitalization: Font.MixedCase
                DialogButtonBox.buttonRole: DialogButtonBox.RejectRole
            }
            Button {
                objectName: "kanbanDeleteYes"
                text: qsTr("Delete Task")
                font.capitalization: Font.MixedCase
                palette.buttonText: theme.colors.red
                DialogButtonBox.buttonRole: DialogButtonBox.AcceptRole
            }
        }
        onAccepted: kanban.remove(taskId)
    }

    Dialog {
        id: helpDialog
        objectName: "kanbanHelp"
        title: qsTr("How Kanban Works")
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        width: Math.min(page.width, 460)
        background: Rectangle {
            color: theme.background
            border.color: theme.colors.selection
            radius: theme.radius
        }
        ColumnLayout {
            width: parent.width
            spacing: 10
            Label {
                Layout.fillWidth: true
                text: qsTr("You don’t run the tasks; your bots do. Put a task in Ready with someone assigned and that bot picks it up within a minute.")
                wrapMode: Text.Wrap
            }
            Repeater {
                model: ["blocked", "triage", "todo", "scheduled", "ready", "running", "review", "done"]
                delegate: RowLayout {
                    required property string modelData
                    Layout.fillWidth: true
                    spacing: 8
                    Rectangle {
                        Layout.alignment: Qt.AlignTop
                        Layout.topMargin: 6
                        width: 8
                        height: 8
                        radius: 4
                        color: page.tone(modelData)
                    }
                    Label {
                        Layout.fillWidth: true
                        text: "<b>" + kanban.label(modelData) + "</b>  " + kanban.help(modelData)
                        textFormat: Text.StyledText
                        wrapMode: Text.Wrap
                    }
                }
            }
            Label {
                Layout.fillWidth: true
                text: qsTr("Press a task to open it. Right-click it, or press its ⋯, for Move To, Assign To and Delete.")
                wrapMode: Text.Wrap
                color: theme.colors.muted
            }
        }
        footer: DialogButtonBox {
            AccentButton {
                text: qsTr("Done")
                DialogButtonBox.buttonRole: DialogButtonBox.AcceptRole
            }
        }
    }

    Dialog {
        id: renameDialog
        objectName: "kanbanRenameDialog"
        title: qsTr("Rename Board")
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        width: Math.min(page.width, 420)
        background: Rectangle {
            color: theme.background
            border.color: theme.colors.selection
            radius: theme.radius
        }
        TextField {
            id: boardName
            objectName: "kanbanBoardNameField"
            width: parent.width
            selectByMouse: true
            onAccepted: if (text.trim().length > 0) renameDialog.accept()
        }
        footer: DialogButtonBox {
            Button {
                text: qsTr("Cancel")
                flat: true
                font.capitalization: Font.MixedCase
                DialogButtonBox.buttonRole: DialogButtonBox.RejectRole
            }
            AccentButton {
                objectName: "kanbanBoardNameSave"
                text: qsTr("Rename")
                enabled: boardName.text.trim().length > 0
                DialogButtonBox.buttonRole: DialogButtonBox.AcceptRole
            }
        }
        onAccepted: kanban.renameBoard(boardName.text)
    }

    Dialog {
        id: deleteBoardDialog
        objectName: "kanbanDeleteBoardDialog"
        title: qsTr("Delete “%1”?").arg(kanban.boardTitle)
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        width: Math.min(page.width, 420)
        background: Rectangle {
            color: theme.background
            border.color: theme.colors.selection
            radius: theme.radius
        }
        Label {
            width: parent.width
            text: deleteBoardDialog.visible ? kanban.deleteBoardMessage() : ""
            wrapMode: Text.Wrap
        }
        footer: DialogButtonBox {
            Button {
                text: qsTr("Cancel")
                flat: true
                font.capitalization: Font.MixedCase
                DialogButtonBox.buttonRole: DialogButtonBox.RejectRole
            }
            Button {
                objectName: "kanbanDeleteBoardYes"
                text: qsTr("Delete Board")
                font.capitalization: Font.MixedCase
                palette.buttonText: theme.colors.red
                DialogButtonBox.buttonRole: DialogButtonBox.AcceptRole
            }
        }
        onAccepted: kanban.deleteBoard()
    }

    KanbanNewTask {
        id: newTask
        Connections {
            target: backend.kanban
            function onNewTaskAsked() { newTask.begin() }
        }
    }
    KanbanTask {
        id: taskSheet
        onAskDelete: (id) => page.askDelete(id)
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 8

        // The board button, the search, How Kanban Works and New Task.
        RowLayout {
            Layout.fillWidth: true
            Button {
                id: boardButton
                objectName: "kanbanBoardButton"
                flat: true
                enabled: kanban.boards.length > 0
                font.pixelSize: 18
                font.bold: true
                font.capitalization: Font.MixedCase
                text: kanban.boardTitle + "  ▾"
                onClicked: boardMenu.popup(boardButton, 0, boardButton.height)
                Menu {
                    id: boardMenu
                    objectName: "kanbanBoards"
                    title: qsTr("Boards")
                    Instantiator {
                        model: kanban.boards
                        delegate: MenuItem {
                            objectName: "kanbanBoard-" + index
                            checkable: true
                            checked: modelData.selected
                            text: modelData.title + "  ·  " + modelData.subtitle
                            onTriggered: kanban.pickBoard(modelData.slug)
                        }
                        onObjectAdded: (index, object) => boardMenu.insertItem(index, object)
                        onObjectRemoved: (index, object) => boardMenu.removeItem(object)
                    }
                    MenuSeparator {}
                    MenuItem {
                        objectName: "kanbanRenameBoard"
                        text: qsTr("Rename Board…")
                        onTriggered: {
                            boardName.text = kanban.boardTitle
                            renameDialog.open()
                            boardName.selectAll()
                            boardName.forceActiveFocus()
                        }
                    }
                    MenuItem {
                        objectName: "kanbanDeleteBoard"
                        text: qsTr("Delete Board…")
                        enabled: kanban.boardDeletable
                        onTriggered: deleteBoardDialog.open()
                    }
                }
            }
            Item { Layout.fillWidth: true }
            TextField {
                id: search
                objectName: "kanbanSearch"
                Layout.preferredWidth: 220
                placeholderText: qsTr("Search Tasks")
                selectByMouse: true
                text: kanban.search
                onTextEdited: kanban.search = text
            }
            Button {
                objectName: "kanbanHelpButton"
                flat: true
                focusPolicy: Qt.NoFocus
                text: "ⓘ"
                Accessible.name: qsTr("How Kanban Works")
                ToolTip.visible: hovered
                ToolTip.text: qsTr("How Kanban Works")
                onClicked: helpDialog.open()
            }
            Button {
                objectName: "kanbanNewButton"
                flat: true
                focusPolicy: Qt.NoFocus
                text: "+"
                enabled: backend.status === "connected"
                Accessible.name: qsTr("New Task")
                ToolTip.visible: hovered
                ToolTip.text: qsTr("New Task")
                onClicked: newTask.begin()
            }
        }

        // The status chips, Blocked first.
        ListView {
            id: chips
            objectName: "kanbanChips"
            Layout.fillWidth: true
            Layout.preferredHeight: 36
            orientation: ListView.Horizontal
            spacing: 8
            clip: true
            model: kanban.chips
            delegate: AbstractButton {
                id: chip
                required property int index
                required property string status
                required property string label
                required property int taskCount
                required property bool selected
                objectName: "kanbanChip-" + status
                height: 36
                leftPadding: 14
                rightPadding: 14
                checkable: false
                Accessible.name: label + ", " + taskCount
                onClicked: kanban.pickStatus(status)
                background: Rectangle {
                    radius: height / 2
                    color: chip.selected ? Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.16) : theme.colors.selection
                }
                contentItem: RowLayout {
                    spacing: 6
                    Rectangle {
                        width: 8
                        height: 8
                        radius: 4
                        color: page.tone(chip.status)
                    }
                    Label {
                        text: chip.label
                        font.bold: chip.taskCount > 0
                        color: chip.selected ? theme.accent
                             : chip.status === "blocked" && chip.taskCount > 0 ? theme.colors.red
                             : chip.taskCount > 0 ? theme.foreground : theme.colors.muted
                    }
                    Label {
                        text: chip.taskCount
                        color: chip.selected ? theme.accent
                             : chip.status === "blocked" && chip.taskCount > 0 ? theme.colors.red : theme.colors.muted
                    }
                }
            }
        }

        // Loading, or a board that couldn't be read.
        BusyIndicator {
            objectName: "kanbanLoading"
            Layout.alignment: Qt.AlignHCenter
            visible: !kanban.loaded && kanban.loading && kanban.error.length === 0
            running: visible
        }
        ColumnLayout {
            objectName: "kanbanError"
            Layout.alignment: Qt.AlignHCenter
            Layout.topMargin: 40
            visible: !kanban.loaded && kanban.error.length > 0
            Label {
                Layout.alignment: Qt.AlignHCenter
                text: qsTr("Couldn’t Load the Board")
                font.bold: true
            }
            Label {
                Layout.alignment: Qt.AlignHCenter
                text: qsTr("Check your connection, then try again.")
                color: theme.colors.muted
            }
            Button {
                objectName: "kanbanTryAgain"
                Layout.alignment: Qt.AlignHCenter
                font.capitalization: Font.MixedCase
                text: kanban.loading ? qsTr("Trying…") : qsTr("Try Again")
                enabled: !kanban.loading
                onClicked: kanban.refresh()
            }
            Label {
                Layout.alignment: Qt.AlignHCenter
                text: kanban.error
                color: theme.colors.muted
                font.pixelSize: 12
            }
        }

        // Nothing in the chosen status.
        ColumnLayout {
            objectName: "kanbanEmpty"
            Layout.alignment: Qt.AlignHCenter
            Layout.topMargin: 40
            spacing: 6
            visible: kanban.loaded && taskList.count === 0
            Label {
                Layout.alignment: Qt.AlignHCenter
                text: "▦"
                font.pixelSize: 34
                color: theme.colors.muted
            }
            Label {
                objectName: "kanbanEmptyTitle"
                Layout.alignment: Qt.AlignHCenter
                font.bold: true
                text: page.searching ? qsTr("No Results for “%1”").arg(kanban.search.trim())
                                     : qsTr("Nothing in %1").arg(kanban.label(kanban.status))
            }
            Label {
                Layout.alignment: Qt.AlignHCenter
                color: theme.colors.muted
                text: page.searching ? qsTr("Try another word, or another status.") : kanban.help(kanban.status)
            }
            AccentButton {
                objectName: "kanbanEmptyNew"
                Layout.alignment: Qt.AlignHCenter
                Layout.topMargin: 6
                visible: !page.searching && !kanban.locked(kanban.status) && kanban.status !== "done"
                text: qsTr("New Task")
                onClicked: newTask.begin()
            }
        }

        // The tasks of the chosen status.
        Label {
            objectName: "kanbanHeading"
            Layout.fillWidth: true
            Layout.leftMargin: 16
            visible: taskList.count > 0 && kanban.status !== "done"
            text: kanban.heading
            color: theme.colors.muted
            font.pixelSize: 12
        }
        ListView {
            id: taskList
            objectName: "kanbanList"
            Layout.fillWidth: true
            Layout.fillHeight: true
            visible: count > 0
            clip: true
            model: kanban.tasks
            ScrollBar.vertical: ScrollBar {}
            delegate: Column {
                id: entry
                required property int index
                required property string taskId
                required property string title
                required property string head
                required property var bits
                required property string spoken
                required property string heading
                required property bool first
                width: taskList.width
                // Done reads as history: Today, Yesterday, This Week, then months.
                Label {
                    visible: entry.first && kanban.status === "done"
                    height: visible ? implicitHeight + 16 : 0
                    leftPadding: 16
                    topPadding: 12
                    text: entry.heading
                    color: theme.colors.muted
                    font.pixelSize: 12
                }
                ItemDelegate {
                    id: row
                    objectName: "kanbanTask-" + entry.index
                    width: parent.width
                    topPadding: 13
                    bottomPadding: 13
                    leftPadding: 16
                    rightPadding: 8
                    Accessible.name: entry.spoken
                    onClicked: {
                        taskSheet.tab = 0
                        kanban.openTaskSheet(entry.taskId)
                    }
                    TapHandler {
                        acceptedButtons: Qt.RightButton
                        onTapped: (point) => taskMenu.show(row, entry.taskId, point.position.x, point.position.y)
                    }
                    contentItem: RowLayout {
                        spacing: 14
                        Item {
                            Layout.alignment: Qt.AlignTop
                            width: 32
                            height: 32
                            Image {
                                anchors.fill: parent
                                visible: entry.head.length > 0
                                source: entry.head.length > 0 ? entry.head + (theme.light ? "" : "&dark=1") : ""
                                sourceSize: Qt.size(64, 64)
                                asynchronous: true
                            }
                            // No one runs it: a dashed square.
                            Canvas {
                                anchors.fill: parent
                                visible: entry.head.length === 0
                                onPaint: {
                                    const ctx = getContext("2d")
                                    ctx.reset()
                                    ctx.strokeStyle = theme.colors.muted
                                    ctx.lineWidth = 1.5
                                    ctx.setLineDash([3, 3])
                                    ctx.beginPath()
                                    ctx.roundedRect(1, 1, width - 2, height - 2, 8, 8)
                                    ctx.stroke()
                                }
                            }
                        }
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 2
                            Label {
                                Layout.fillWidth: true
                                text: entry.title
                                wrapMode: Text.Wrap
                                maximumLineCount: 3
                                elide: Text.ElideRight
                            }
                            Flow {
                                Layout.fillWidth: true
                                spacing: 0
                                Repeater {
                                    model: entry.bits
                                    delegate: Label {
                                        required property var modelData
                                        required property int index
                                        text: (index > 0 ? " · " : "") + modelData.text
                                        color: modelData.alert ? theme.colors.red : theme.colors.muted
                                        font.bold: modelData.alert
                                        font.pixelSize: 12
                                    }
                                }
                            }
                        }
                        ToolButton {
                            objectName: "kanbanActions-" + entry.index
                            Layout.alignment: Qt.AlignTop
                            text: "⋯"
                            focusPolicy: Qt.NoFocus
                            Accessible.name: qsTr("More")
                            onClicked: taskMenu.show(this, entry.taskId, 0, height)
                        }
                    }
                }
                Rectangle {
                    x: 62
                    width: parent.width - 62
                    height: 1
                    color: theme.colors.selection
                }
            }
        }
        Item {
            Layout.fillHeight: true
            visible: taskList.count === 0
        }
    }

    // Archived, with Undo for a few seconds.
    Rectangle {
        objectName: "kanbanUndo"
        visible: kanban.undo.id !== undefined
        anchors.bottom: parent.bottom
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottomMargin: 16
        width: undoRow.implicitWidth + 32
        height: undoRow.implicitHeight + 16
        radius: height / 2
        color: theme.colors.selection
        RowLayout {
            id: undoRow
            anchors.centerIn: parent
            spacing: 12
            ColumnLayout {
                spacing: 0
                Label {
                    text: qsTr("Archived")
                    font.bold: true
                }
                Label {
                    text: qsTr("Archived tasks are on the desktop board.")
                    color: theme.colors.muted
                    font.pixelSize: 12
                }
            }
            Button {
                objectName: "kanbanUndoButton"
                flat: true
                font.capitalization: Font.MixedCase
                text: qsTr("Undo")
                onClicked: kanban.undoArchive()
            }
        }
    }
}
