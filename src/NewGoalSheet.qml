// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// New Goal (docs/goals.md, step 1): a finish line, an optional date and one-line why, a number to reach or a few
// milestones. Only the name is needed; the goal opens once it's made.
Dialog {
    id: sheet
    objectName: "newGoalSheet"
    readonly property var tasks: backend.tasks
    property string color: "blue"

    function begin() {
        nameField.text = ""
        whyField.text = ""
        dueField.text = ""
        unitField.text = ""
        startField.text = ""
        targetField.text = ""
        milestonesField.text = ""
        color = tasks.nextColor()
        open()
    }

    onOpened: nameField.forceActiveFocus()
    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(parent ? parent.width - 40 : 480, 480)
    modal: true
    title: qsTr("New Goal")
    background: Rectangle { color: theme.background; border.color: theme.colors.selection; radius: theme.radius }
    contentItem: ColumnLayout {
        spacing: 6
        TextField {
            id: nameField
            objectName: "newGoalName"
            Layout.fillWidth: true
            selectByMouse: true
            placeholderText: qsTr("What do you want to finish?")
        }
        TextField {
            id: whyField
            objectName: "newGoalWhy"
            Layout.fillWidth: true
            selectByMouse: true
            placeholderText: qsTr("Why it matters (optional)")
        }
        TextField {
            id: dueField
            objectName: "newGoalDue"
            Layout.fillWidth: true
            selectByMouse: true
            placeholderText: qsTr("By a date, like 2027-03-31 (optional)")
        }
        Label { text: qsTr("A number to reach (optional)"); color: theme.colors.muted; font.pixelSize: 12 }
        RowLayout {
            Layout.fillWidth: true
            TextField { id: startField; objectName: "newGoalStart"; Layout.fillWidth: true; selectByMouse: true; placeholderText: qsTr("From, like 0") }
            TextField { id: targetField; objectName: "newGoalTarget"; Layout.fillWidth: true; selectByMouse: true; placeholderText: qsTr("To, like 1000") }
            TextField { id: unitField; objectName: "newGoalUnit"; Layout.fillWidth: true; selectByMouse: true; placeholderText: qsTr("Unit, like testers") }
        }
        Label { text: qsTr("Milestones, one a line (optional)"); color: theme.colors.muted; font.pixelSize: 12 }
        TextArea {
            id: milestonesField
            objectName: "newGoalMilestones"
            Layout.fillWidth: true
            Layout.preferredHeight: 70
            selectByMouse: true
            wrapMode: TextEdit.Wrap
        }
        Row {
            spacing: 6
            Repeater {
                model: ["blue", "green", "orange", "red", "purple", "pink", "teal", "yellow", "gray"]
                delegate: Rectangle {
                    required property string modelData
                    objectName: "newGoalColor-" + modelData
                    width: 20
                    height: 20
                    radius: 10
                    color: page_tint(modelData)
                    border.width: sheet.color === modelData ? 3 : 0
                    border.color: theme.foreground
                    Accessible.role: Accessible.RadioButton
                    Accessible.name: modelData
                    MouseArea { anchors.fill: parent; onClicked: sheet.color = parent.modelData }
                    function page_tint(c) {
                        switch (c) {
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
                }
            }
        }
        RowLayout {
            Layout.alignment: Qt.AlignRight
            Button { flat: true; font.capitalization: Font.MixedCase; text: qsTr("Cancel"); onClicked: sheet.close() }
            Button {
                objectName: "newGoalAdd"
                font.capitalization: Font.MixedCase
                text: qsTr("Add Goal")
                enabled: nameField.text.trim().length > 0 && backend.status === "connected"
                onClicked: {
                    const made = sheet.tasks.addGoal({"title": nameField.text, "why": whyField.text, "due": dueField.text,
                                                      "color": sheet.color, "start": startField.text, "target": targetField.text,
                                                      "unit": unitField.text,
                                                      "milestones": milestonesField.text.split("\n")})
                    if (made) {
                        sheet.tasks.view = "goals"
                        sheet.close()
                    }
                }
            }
        }
    }
}
