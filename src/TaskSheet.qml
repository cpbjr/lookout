// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// A task's sheet: its name, notes, when it's due, its list, its goal and milestone, priority and repeat. A change is
// sent when the field is left or a menu picks; Delete takes it away, with Undo on the page.
Dialog {
    id: sheet
    objectName: "taskSheet"
    readonly property var tasks: backend.tasks
    readonly property var task: tasks.taskDetail
    readonly property string taskId: tasks.openTask

    function save(fields) { if (taskId.length > 0) tasks.updateTask(taskId, fields) }
    function isoDay(offset) {
        const d = new Date()
        d.setDate(d.getDate() + offset)
        return d.getFullYear() + "-" + String(d.getMonth() + 1).padStart(2, "0") + "-" + String(d.getDate()).padStart(2, "0")
    }
    readonly property var goalList: [{"id": "", "title": qsTr("No goal")}].concat(tasks.goalChoices)
    readonly property var milestones: {
        for (const g of tasks.goalChoices)
            if (g.id === (task.goal || ""))
                return [{"id": "", "title": qsTr("No milestone")}].concat(g.milestones)
        return []
    }

    Connections {
        target: sheet.tasks
        function onDetailChanged() {
            if (sheet.taskId.length > 0 && !sheet.visible)
                sheet.open()
            else if (sheet.taskId.length === 0 && sheet.visible)
                sheet.close()
        }
    }
    onOpened: {
        titleField.text = task.title || ""
        notesField.text = task.notes || ""
        dayField.text = task.day || ""
        timeField.text = task.time || ""
    }
    onClosed: {
        if (taskId.length > 0) {
            save({"title": titleField.text, "notes": notesField.text})
            tasks.closeTask()
        }
    }

    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(parent ? parent.width - 40 : 520, 520)
    modal: true
    background: Rectangle { color: theme.background; border.color: theme.colors.selection; radius: theme.radius }
    contentItem: ColumnLayout {
        spacing: 6
        RowLayout {
            Layout.fillWidth: true
            CheckBox {
                objectName: "taskSheetDone"
                checked: !!sheet.task.done
                Accessible.name: qsTr("Done")
                onToggled: sheet.tasks.setDone(sheet.taskId, checked)
            }
            TextField {
                id: titleField
                objectName: "taskSheetTitle"
                Layout.fillWidth: true
                font.pixelSize: 16
                selectByMouse: true
                onEditingFinished: sheet.save({"title": text})
            }
        }
        Label {
            visible: text.length > 0
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            color: theme.colors.muted
            font.pixelSize: 12
            text: [sheet.task.who || "", sheet.task.statusNote || "", sheet.task.steps || ""].filter(t => t.length > 0).join(" · ")
        }
        TextArea {
            id: notesField
            objectName: "taskSheetNotes"
            Layout.fillWidth: true
            Layout.preferredHeight: 90
            wrapMode: TextEdit.Wrap
            selectByMouse: true
            placeholderText: qsTr("Notes")
            onEditingFinished: sheet.save({"notes": text})
        }
        GridLayout {
            columns: 2
            columnSpacing: 10
            Layout.fillWidth: true
            Label { text: qsTr("Due"); color: theme.colors.muted }
            RowLayout {
                Layout.fillWidth: true
                TextField {
                    id: dayField
                    objectName: "taskSheetDay"
                    Layout.preferredWidth: 120
                    selectByMouse: true
                    placeholderText: "2027-01-31"
                    onEditingFinished: sheet.save({"day": text})
                }
                TextField {
                    id: timeField
                    objectName: "taskSheetTime"
                    Layout.preferredWidth: 80
                    selectByMouse: true
                    placeholderText: "17:00"
                    enabled: dayField.text.trim().length > 0
                    onEditingFinished: sheet.save({"time": text})
                }
                Button {
                    objectName: "taskSheetToday"
                    flat: true
                    font.capitalization: Font.MixedCase
                    text: qsTr("Today")
                    onClicked: { dayField.text = sheet.isoDay(0); sheet.save({"day": dayField.text}) }
                }
                Button {
                    objectName: "taskSheetTomorrow"
                    flat: true
                    font.capitalization: Font.MixedCase
                    text: qsTr("Tomorrow")
                    onClicked: { dayField.text = sheet.isoDay(1); sheet.save({"day": dayField.text}) }
                }
                Button {
                    objectName: "taskSheetNoDate"
                    flat: true
                    font.capitalization: Font.MixedCase
                    text: qsTr("None")
                    onClicked: { dayField.text = ""; timeField.text = ""; sheet.save({"day": "", "time": ""}) }
                }
            }
            Label { text: qsTr("List"); color: theme.colors.muted }
            ComboBox {
                objectName: "taskSheetList"
                Layout.fillWidth: true
                textRole: "name"
                valueRole: "id"
                model: [{"id": "", "name": qsTr("Inbox")}].concat(sheet.tasks.lists)
                currentIndex: Math.max(0, model.findIndex(l => l.id === (sheet.task.list || "")))
                onActivated: sheet.save({"list": currentValue})
            }
            Label { text: qsTr("Goal"); color: theme.colors.muted; visible: sheet.tasks.goalsAvailable }
            ComboBox {
                objectName: "taskSheetGoal"
                visible: sheet.tasks.goalsAvailable
                Layout.fillWidth: true
                textRole: "title"
                valueRole: "id"
                model: sheet.goalList
                currentIndex: Math.max(0, model.findIndex(g => g.id === (sheet.task.goal || "")))
                onActivated: sheet.save({"goal": currentValue, "milestone": ""})
            }
            Label { text: qsTr("Milestone"); color: theme.colors.muted; visible: sheet.milestones.length > 1 }
            ComboBox {
                objectName: "taskSheetMilestone"
                visible: sheet.milestones.length > 1
                Layout.fillWidth: true
                textRole: "title"
                valueRole: "id"
                model: sheet.milestones
                currentIndex: Math.max(0, model.findIndex(m => m.id === (sheet.task.milestone || "")))
                onActivated: sheet.save({"milestone": currentValue})
            }
            Label { text: qsTr("Priority"); color: theme.colors.muted }
            ComboBox {
                objectName: "taskSheetPriority"
                Layout.fillWidth: true
                textRole: "label"
                valueRole: "value"
                model: [{"value": 0, "label": qsTr("None")}, {"value": 1, "label": qsTr("High")},
                        {"value": 2, "label": qsTr("Medium")}, {"value": 3, "label": qsTr("Low")}]
                currentIndex: Math.max(0, model.findIndex(p => p.value === (sheet.task.priority || 0)))
                onActivated: sheet.save({"priority": currentValue})
            }
            Label { text: qsTr("Repeat"); color: theme.colors.muted; visible: !!sheet.task.mine }
            ComboBox {
                objectName: "taskSheetRepeat"
                visible: !!sheet.task.mine
                Layout.fillWidth: true
                textRole: "label"
                valueRole: "value"
                model: [{"value": "", "label": qsTr("Never")}, {"value": "daily", "label": qsTr("Every Day")},
                        {"value": "weekdays", "label": qsTr("Weekdays")}, {"value": "weekly", "label": qsTr("Every Week")},
                        {"value": "monthly", "label": qsTr("Every Month")}, {"value": "yearly", "label": qsTr("Every Year")}]
                currentIndex: Math.max(0, model.findIndex(r => r.value === (sheet.task.repeat || "")))
                onActivated: sheet.save({"repeat": currentValue})
            }
        }
        RowLayout {
            Layout.fillWidth: true
            Button {
                objectName: "taskSheetDelete"
                flat: true
                font.capitalization: Font.MixedCase
                palette.buttonText: theme.colors.red
                text: qsTr("Delete Task")
                onClicked: {
                    const id = sheet.taskId
                    sheet.tasks.closeTask()
                    sheet.tasks.deleteTask(id)
                }
            }
            Item { Layout.fillWidth: true }
            Button {
                objectName: "taskSheetClose"
                font.capitalization: Font.MixedCase
                text: qsTr("Done")
                onClicked: sheet.close()
            }
        }
    }
}
