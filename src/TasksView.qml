// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Tasks and Goals (HQ's Tasks page): one view at a time, picked in a row of pills: Goals, Today, Upcoming, Inbox,
// each of your lists, and Bots once a bot has a task of its own. A task's box ticks it; pressing its name opens it.
// A goal opens its page in place, with its progress, pace, milestones and the tasks under them.
Item {
    id: page
    objectName: "tasksView"
    readonly property var tasks: backend.tasks
    readonly property var detail: tasks.goalDetail
    readonly property bool onGoal: tasks.openGoal.length > 0

    function tint(color) {
        switch (color) {
        case "green": return theme.colors.green
        case "orange": return theme.colors.orange
        case "red": return theme.colors.red
        case "purple": case "pink": return theme.colors.magenta
        case "teal": return theme.colors.cyan
        case "yellow": return theme.colors.yellow
        case "gray": return theme.colors.muted
        default: return theme.colors.blue
        }
    }
    function paceColor(tone) {
        return tone === "late" ? theme.colors.red : tone === "behind" ? theme.colors.orange : theme.colors.green
    }

    // One task's row: its box, its priority mark and name, when, and what a bot has for you under it.
    component TaskRow: RowLayout {
        id: taskRow
        required property var modelData
        readonly property var row: modelData
        property string prefix: "task"
        objectName: prefix + "Row-" + row.id
        width: parent ? parent.width : 0
        spacing: 8
        CheckBox {
            objectName: taskRow.prefix + "Done-" + taskRow.row.id
            checked: taskRow.row.done
            Accessible.name: qsTr("Done: %1").arg(taskRow.row.title)
            onToggled: page.tasks.setDone(taskRow.row.id, checked)
        }
        ColumnLayout {
            Layout.fillWidth: true
            spacing: 0
            Label {
                objectName: taskRow.prefix + "Title-" + taskRow.row.id
                Layout.fillWidth: true
                elide: Text.ElideRight
                text: (taskRow.row.mark.length > 0 ? taskRow.row.mark + " " : "") + taskRow.row.title
                font.strikeout: taskRow.row.done
                color: taskRow.row.done ? theme.colors.muted : theme.foreground
                Accessible.name: taskRow.row.title + (taskRow.row.spoken.length > 0 ? ", " + taskRow.row.spoken : "")
                MouseArea {
                    anchors.fill: parent
                    cursorShape: Qt.PointingHandCursor
                    acceptedButtons: Qt.LeftButton | Qt.RightButton
                    onClicked: (mouse) => {
                        if (mouse.button === Qt.RightButton)
                            rowMenu.show(taskRow, taskRow.row.id, mouse.x, mouse.y)
                        else
                            page.tasks.openTaskSheet(taskRow.row.id)
                    }
                }
            }
            Label {
                objectName: taskRow.prefix + "Note-" + taskRow.row.id
                visible: text.length > 0
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                font.pixelSize: 12
                color: taskRow.row.tone === "needsYou" ? theme.colors.orange : taskRow.row.tone === "ready" ? theme.colors.green : theme.colors.muted
                text: taskRow.row.note
            }
        }
        Label {
            visible: taskRow.row.goal.length > 0 && page.tasks.view !== "goals"
            text: "◎ " + taskRow.row.goal
            font.pixelSize: 12
            color: page.tint(taskRow.row.goalColor)
            elide: Text.ElideRight
            Layout.maximumWidth: 160
        }
        Label {
            visible: taskRow.row.tags.length > 0
            text: taskRow.row.tags.map(t => "#" + t).join(" ")
            font.pixelSize: 12
            color: theme.colors.muted
        }
        Label {
            visible: taskRow.row.steps.length > 0
            text: taskRow.row.steps
            font.pixelSize: 12
            color: theme.colors.muted
        }
        Label {
            visible: taskRow.row.repeats
            text: "↻"
            color: theme.colors.muted
            Accessible.name: qsTr("Repeats")
        }
        Label {
            objectName: taskRow.prefix + "When-" + taskRow.row.id
            visible: text.length > 0
            text: taskRow.row.when
            font.pixelSize: 12
            color: taskRow.row.late ? theme.colors.red : theme.colors.muted
        }
        ToolButton {
            objectName: taskRow.prefix + "More-" + taskRow.row.id
            text: "⋯"
            Accessible.name: qsTr("More for %1").arg(taskRow.row.title)
            onClicked: rowMenu.show(this, taskRow.row.id, 0, height)
        }
    }

    Menu {
        id: rowMenu
        objectName: "tasksRowMenu"
        property string taskId: ""
        function show(from, id, x, y) {
            taskId = id
            popup(from, x, y)
        }
        MenuItem {
            text: qsTr("Open")
            onTriggered: page.tasks.openTaskSheet(rowMenu.taskId)
        }
        MenuSeparator {}
        MenuItem {
            objectName: "tasksDelete"
            text: qsTr("Delete Task")
            onTriggered: page.tasks.deleteTask(rowMenu.taskId)
        }
    }

    TaskSheet { id: taskSheet }
    NewGoalSheet { id: newGoal }

    Dialog {
        id: deleteGoalDialog
        objectName: "goalDeleteDialog"
        title: qsTr("Delete “%1”?").arg(page.detail.title || "")
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        width: Math.min(page.width, 420)
        background: Rectangle { color: theme.background; border.color: theme.colors.selection; radius: theme.radius }
        Label {
            width: parent.width
            wrapMode: Text.Wrap
            text: qsTr("The goal goes. Its tasks stay, with no goal.")
        }
        footer: DialogButtonBox {
            Button { text: qsTr("Cancel"); flat: true; font.capitalization: Font.MixedCase; DialogButtonBox.buttonRole: DialogButtonBox.RejectRole }
            Button {
                objectName: "goalDeleteYes"
                text: qsTr("Delete Goal")
                font.capitalization: Font.MixedCase
                palette.buttonText: theme.colors.red
                DialogButtonBox.buttonRole: DialogButtonBox.AcceptRole
            }
        }
        onAccepted: page.tasks.deleteGoal(page.tasks.openGoal)
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 8

        // The pills.
        Flickable {
            visible: !page.onGoal
            Layout.fillWidth: true
            Layout.preferredHeight: pillRow.implicitHeight
            contentWidth: pillRow.implicitWidth
            clip: true
            flickableDirection: Flickable.HorizontalFlick
            Row {
                id: pillRow
                spacing: 4
                Repeater {
                    model: page.tasks.pills
                    delegate: Button {
                        required property var modelData
                        objectName: "tasksPill-" + modelData.key
                        flat: page.tasks.view !== modelData.key
                        highlighted: page.tasks.view === modelData.key
                        font.capitalization: Font.MixedCase
                        text: modelData.label + (modelData.count > 0 ? "  " + modelData.count : "")
                        palette.buttonText: modelData.color.length > 0 && page.tasks.view !== modelData.key ? page.tint(modelData.color) : theme.foreground
                        onClicked: page.tasks.view = modelData.key
                    }
                }
            }
        }

        // A new task in this view (Enter adds it), or New Goal on Goals.
        RowLayout {
            visible: !page.onGoal
            Layout.fillWidth: true
            TextField {
                id: newTask
                objectName: "tasksNew"
                Layout.fillWidth: true
                visible: page.tasks.view !== "goals"
                selectByMouse: true
                enabled: backend.status === "connected" && page.tasks.loaded
                placeholderText: page.tasks.view === "today" ? qsTr("New task for today") : qsTr("New task")
                onAccepted: if (page.tasks.addTask(text)) text = ""
            }
            Item { Layout.fillWidth: true; visible: page.tasks.view === "goals" }
            Button {
                objectName: "goalsNew"
                visible: page.tasks.view === "goals"
                font.capitalization: Font.MixedCase
                text: "+  " + qsTr("New Goal")
                enabled: backend.status === "connected"
                onClicked: newGoal.begin()
            }
        }

        Label {
            objectName: "tasksError"
            visible: text.length > 0
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            color: theme.colors.red
            text: page.tasks.error
        }
        BusyIndicator {
            visible: page.tasks.loading && !page.tasks.loaded
            Layout.alignment: Qt.AlignHCenter
        }
        Label {
            objectName: "tasksEmpty"
            visible: text.length > 0 && page.tasks.loaded && !page.onGoal
            Layout.fillWidth: true
            Layout.topMargin: 24
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
            color: theme.colors.muted
            text: page.tasks.emptyText
        }

        // The view's groups of tasks.
        ScrollView {
            objectName: "tasksList"
            visible: page.tasks.view !== "goals" && !page.onGoal
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            contentWidth: availableWidth
            Column {
                width: parent.width
                spacing: 12
                Repeater {
                    model: page.tasks.groups
                    delegate: Column {
                        id: group
                        required property var modelData
                        required property int index
                        objectName: "tasksGroup-" + index
                        width: parent.width
                        spacing: 2
                        Label {
                            objectName: "tasksHeading-" + group.index
                            visible: text.length > 0
                            text: group.modelData.title + (group.modelData.detail.length > 0 ? "  ·  " + group.modelData.detail : "")
                            font.bold: true
                            color: group.modelData.kind === "overdue" ? theme.colors.red : group.modelData.kind === "waiting" ? theme.colors.orange : theme.foreground
                        }
                        Repeater {
                            model: group.modelData.rows
                            delegate: TaskRow {}
                        }
                        Label {
                            visible: group.modelData.more.length > 0
                            text: group.modelData.more + "  ›"
                            font.pixelSize: 12
                            color: theme.colors.muted
                            MouseArea {
                                anchors.fill: parent
                                cursorShape: Qt.PointingHandCursor
                                onClicked: page.tasks.view = "list:" + group.modelData.key
                            }
                        }
                    }
                }
            }
        }

        // Goals: Active, then Someday, Achieved and Let Go.
        ScrollView {
            objectName: "goalsList"
            visible: page.tasks.view === "goals" && !page.onGoal
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            contentWidth: availableWidth
            Column {
                width: parent.width
                spacing: 12
                Repeater {
                    model: page.tasks.goalGroups
                    delegate: Column {
                        id: goalGroup
                        required property var modelData
                        width: parent.width
                        spacing: 6
                        Label {
                            visible: text.length > 0
                            text: goalGroup.modelData.title
                            font.bold: true
                            color: theme.colors.muted
                        }
                        Repeater {
                            model: goalGroup.modelData.goals
                            delegate: ItemDelegate {
                                id: card
                                required property var modelData
                                objectName: "goalCard-" + modelData.id
                                width: parent.width
                                Accessible.name: modelData.title + ", " + (modelData.fraction >= 0 ? modelData.percent : qsTr("No plan yet"))
                                                 + (modelData.pace.length > 0 ? ", " + modelData.pace : "")
                                onClicked: page.tasks.openGoalPage(modelData.id)
                                contentItem: ColumnLayout {
                                    spacing: 4
                                    RowLayout {
                                        Layout.fillWidth: true
                                        Rectangle { width: 10; height: 10; radius: 5; color: page.tint(card.modelData.color) }
                                        Label {
                                            Layout.fillWidth: true
                                            text: card.modelData.title
                                            font.bold: true
                                            elide: Text.ElideRight
                                        }
                                        Label {
                                            objectName: "goalPercent-" + card.modelData.id
                                            text: card.modelData.fraction >= 0 ? card.modelData.percent : ""
                                            color: theme.colors.muted
                                        }
                                    }
                                    ProgressBar {
                                        Layout.fillWidth: true
                                        from: 0
                                        to: 1
                                        value: Math.max(0, card.modelData.fraction)
                                        palette.highlight: page.tint(card.modelData.color)
                                    }
                                    Label {
                                        objectName: "goalLine-" + card.modelData.id
                                        Layout.fillWidth: true
                                        wrapMode: Text.Wrap
                                        font.pixelSize: 12
                                        color: theme.colors.muted
                                        text: card.modelData.status.length > 0 ? card.modelData.status : card.modelData.line
                                    }
                                    Label {
                                        objectName: "goalPace-" + card.modelData.id
                                        visible: text.length > 0
                                        font.pixelSize: 12
                                        color: page.paceColor(card.modelData.paceTone)
                                        text: card.modelData.pace
                                    }
                                    Label {
                                        visible: card.modelData.next.length > 0
                                        Layout.fillWidth: true
                                        elide: Text.ElideRight
                                        font.pixelSize: 12
                                        text: qsTr("Next: %1").arg(card.modelData.next)
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }

        // A goal's page, in place.
        ScrollView {
            objectName: "goalPage"
            visible: page.onGoal
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            contentWidth: availableWidth
            Column {
                width: parent.width
                spacing: 10
                RowLayout {
                    width: parent.width
                    Button {
                        objectName: "goalBack"
                        flat: true
                        font.capitalization: Font.MixedCase
                        text: "‹  " + qsTr("Goals")
                        onClicked: page.tasks.closeGoal()
                    }
                    Item { Layout.fillWidth: true }
                    Button {
                        id: goalMenuButton
                        objectName: "goalMenuButton"
                        flat: true
                        text: "⋯"
                        Accessible.name: qsTr("Goal actions")
                        onClicked: goalMenu.popup(goalMenuButton, 0, goalMenuButton.height)
                        Menu {
                            id: goalMenu
                            objectName: "goalMenu"
                            MenuItem {
                                objectName: "goalPause"
                                visible: page.detail.status === "active"
                                height: visible ? implicitHeight : 0
                                text: qsTr("Pause")
                                onTriggered: page.tasks.setGoalStatus(page.tasks.openGoal, "paused")
                            }
                            MenuItem {
                                objectName: "goalResume"
                                visible: page.detail.status !== "active"
                                height: visible ? implicitHeight : 0
                                text: qsTr("Resume")
                                onTriggered: page.tasks.setGoalStatus(page.tasks.openGoal, "active")
                            }
                            MenuItem {
                                objectName: "goalAchieved"
                                visible: page.detail.status === "active" || page.detail.status === "paused"
                                height: visible ? implicitHeight : 0
                                text: qsTr("Mark Achieved")
                                onTriggered: page.tasks.setGoalStatus(page.tasks.openGoal, "achieved")
                            }
                            MenuItem {
                                objectName: "goalLetGo"
                                visible: page.detail.status === "active" || page.detail.status === "paused"
                                height: visible ? implicitHeight : 0
                                text: qsTr("Let Go")
                                onTriggered: page.tasks.setGoalStatus(page.tasks.openGoal, "let_go")
                            }
                            MenuSeparator {}
                            MenuItem {
                                objectName: "goalDelete"
                                text: qsTr("Delete Goal…")
                                onTriggered: deleteGoalDialog.open()
                            }
                        }
                    }
                }
                RowLayout {
                    width: parent.width
                    Rectangle { width: 12; height: 12; radius: 6; color: page.tint(page.detail.color || "blue") }
                    Label {
                        objectName: "goalTitle"
                        Layout.fillWidth: true
                        text: page.detail.title || ""
                        font.pixelSize: 20
                        font.bold: true
                        wrapMode: Text.Wrap
                    }
                }
                Label {
                    visible: text.length > 0
                    width: parent.width
                    wrapMode: Text.Wrap
                    color: theme.colors.muted
                    text: page.detail.why || ""
                }
                Label {
                    objectName: "goalStatusLine"
                    visible: page.detail.status !== "active" && text.length > 0
                    text: page.detail.statusLine || ""
                    color: theme.colors.muted
                }
                RowLayout {
                    width: parent.width
                    visible: (page.detail.dateRow || "").length > 0
                    Label { text: page.detail.dateRow || "" }
                    Item { Layout.fillWidth: true }
                    Label {
                        objectName: "goalLeft"
                        text: page.detail.left || ""
                        color: (page.detail.left || "").indexOf("late") >= 0 ? theme.colors.red : theme.colors.muted
                    }
                }
                ProgressBar {
                    width: parent.width
                    from: 0
                    to: 1
                    value: Math.max(0, page.detail.fraction || 0)
                    palette.highlight: page.tint(page.detail.color || "blue")
                }
                Label {
                    objectName: "goalBarLine"
                    width: parent.width
                    wrapMode: Text.Wrap
                    color: page.detail.paceTone === "late" ? theme.colors.red : page.detail.paceTone === "behind" ? theme.colors.orange : theme.colors.muted
                    text: page.detail.barLine || ""
                }
                // Rule 5: the last task of a milestone, or the last milestone, offers to finish it; never by itself.
                Frame {
                    objectName: "goalOffer"
                    visible: !!page.detail.offer && page.detail.offer.text !== undefined
                    width: parent.width
                    RowLayout {
                        anchors.fill: parent
                        Label {
                            objectName: "goalOfferText"
                            Layout.fillWidth: true
                            wrapMode: Text.Wrap
                            text: page.detail.offer ? (page.detail.offer.text || "") : ""
                        }
                        Button {
                            objectName: "goalOfferNotYet"
                            flat: true
                            font.capitalization: Font.MixedCase
                            text: qsTr("Not Yet")
                            onClicked: page.tasks.answerOffer(page.tasks.openGoal, false)
                        }
                        Button {
                            objectName: "goalOfferYes"
                            font.capitalization: Font.MixedCase
                            text: page.detail.offer ? (page.detail.offer.yes || "") : ""
                            onClicked: page.tasks.answerOffer(page.tasks.openGoal, true)
                        }
                    }
                }
                // Your number.
                RowLayout {
                    width: parent.width
                    visible: page.detail.measure !== undefined && page.detail.measure.words !== undefined
                    Label {
                        objectName: "goalNumber"
                        Layout.fillWidth: true
                        text: page.detail.measure && page.detail.measure.words ? page.detail.measure.words : ""
                    }
                    TextField {
                        id: numberField
                        objectName: "goalNumberField"
                        Layout.preferredWidth: 120
                        selectByMouse: true
                        placeholderText: qsTr("New number")
                        inputMethodHints: Qt.ImhFormattedNumbersOnly
                        onAccepted: {
                            const value = Number(text.replace(/,/g, ""))
                            if (text.trim().length > 0 && !isNaN(value)) {
                                page.tasks.setMeasure(page.tasks.openGoal, value)
                                text = ""
                            }
                        }
                    }
                }
                // Milestones, each with the tasks under it.
                Repeater {
                    model: page.detail.milestones || []
                    delegate: Column {
                        id: milestone
                        required property var modelData
                        required property int index
                        width: parent.width
                        spacing: 2
                        RowLayout {
                            width: parent.width
                            CheckBox {
                                objectName: "milestoneDone-" + milestone.index
                                checked: milestone.modelData.done
                                Accessible.name: qsTr("Milestone done: %1").arg(milestone.modelData.title)
                                onToggled: page.tasks.setMilestoneDone(page.tasks.openGoal, milestone.modelData.id, checked)
                            }
                            Label {
                                objectName: "milestoneTitle-" + milestone.index
                                Layout.fillWidth: true
                                text: milestone.modelData.title
                                font.bold: true
                                font.strikeout: milestone.modelData.done
                            }
                            Label {
                                visible: text.length > 0
                                text: [milestone.modelData.count, milestone.modelData.due].filter(t => t.length > 0).join(" · ")
                                color: theme.colors.muted
                                font.pixelSize: 12
                            }
                        }
                        Column {
                            x: 24
                            width: parent.width - 24
                            spacing: 2
                            Repeater {
                                model: milestone.modelData.rows
                                delegate: TaskRow { prefix: "goalTask" }
                            }
                            TextField {
                                objectName: "milestoneNewTask-" + milestone.index
                                width: parent.width
                                selectByMouse: true
                                placeholderText: qsTr("New task in %1").arg(milestone.modelData.title)
                                onAccepted: if (page.tasks.addTask(text, page.tasks.openGoal, milestone.modelData.id)) text = ""
                            }
                        }
                    }
                }
                Label {
                    visible: (page.detail.loose || []).length > 0 && (page.detail.milestones || []).length > 0
                    text: qsTr("Other tasks")
                    font.bold: true
                }
                Repeater {
                    model: page.detail.loose || []
                    delegate: TaskRow { prefix: "goalTask" }
                }
                TextField {
                    objectName: "goalNewTask"
                    width: parent.width
                    selectByMouse: true
                    visible: (page.detail.milestones || []).length === 0
                    placeholderText: qsTr("New task for this goal")
                    onAccepted: if (page.tasks.addTask(text, page.tasks.openGoal, "")) text = ""
                }
                TextField {
                    objectName: "goalNewMilestone"
                    width: parent.width
                    selectByMouse: true
                    placeholderText: qsTr("New milestone")
                    onAccepted: {
                        if (text.trim().length > 0) {
                            page.tasks.addMilestone(page.tasks.openGoal, text)
                            text = ""
                        }
                    }
                }
            }
        }

        // Undo for the task just deleted.
        RowLayout {
            objectName: "tasksUndo"
            visible: page.tasks.undo.title !== undefined
            Layout.fillWidth: true
            Label {
                Layout.fillWidth: true
                elide: Text.ElideRight
                text: qsTr("Deleted “%1”").arg(page.tasks.undo.title || "")
            }
            Button {
                objectName: "tasksUndoButton"
                flat: true
                font.capitalization: Font.MixedCase
                text: qsTr("Undo")
                onClicked: page.tasks.undoDelete()
            }
        }
    }
}
