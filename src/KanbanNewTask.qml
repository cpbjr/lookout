// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// New Task (HQ's spec 1x-pages §4.7): what needs doing, who does it, and where it starts, with priority, skills and
// Goal Mode under More Options. Add stays until the gateway takes the task.
Dialog {
    id: sheet
    objectName: "kanbanNewTask"
    readonly property var kanban: backend.kanban
    property string assignee: ""
    property string start: "triage"
    property bool more: false

    function begin() {
        titleField.text = ""
        detailsField.text = ""
        skillsField.text = ""
        priorityField.value = 0
        goalField.checked = false
        more = false
        assignee = kanban.defaultAssignee
        start = kanban.newTaskStart()
        kanban.clearCreateError()
        open()
        titleField.forceActiveFocus()
    }
    function add() {
        kanban.create({ title: titleField.text, body: detailsField.text, assignee: assignee, start: start,
                        priority: priorityField.value, skills: skillsField.text, goalMode: goalField.checked })
    }

    title: qsTr("New Task")
    parent: Overlay.overlay
    anchors.centerIn: parent
    modal: true
    width: Math.min(parent ? parent.width - 40 : 520, 520)
    height: Math.min(parent ? parent.height - 40 : 640, 640)
    closePolicy: kanban.creating ? Popup.NoAutoClose : Popup.CloseOnEscape | Popup.CloseOnPressOutside
    background: Rectangle {
        color: theme.background
        border.color: theme.colors.selection
        radius: theme.radius
    }
    Connections {
        target: sheet.kanban
        function onCreated() { sheet.close() }
    }
    footer: DialogButtonBox {
        Button {
            text: qsTr("Cancel")
            flat: true
            enabled: !sheet.kanban.creating
            font.capitalization: Font.MixedCase
            DialogButtonBox.buttonRole: DialogButtonBox.RejectRole
        }
        AccentButton {
            objectName: "kanbanNewAdd"
            text: sheet.kanban.creating ? qsTr("Adding…") : qsTr("Add")
            enabled: titleField.text.trim().length > 0 && !sheet.kanban.creating
            onClicked: sheet.add()
        }
    }

    ScrollView {
        anchors.fill: parent
        contentWidth: availableWidth
        ColumnLayout {
            width: parent.width
            spacing: 8

            Label {
                objectName: "kanbanNewError"
                visible: sheet.kanban.createError.length > 0
                Layout.fillWidth: true
                text: sheet.kanban.createError
                color: theme.colors.red
                wrapMode: Text.Wrap
            }
            TextField {
                id: titleField
                objectName: "kanbanNewTitle"
                Layout.fillWidth: true
                placeholderText: qsTr("What needs doing?")
                selectByMouse: true
                onAccepted: detailsField.forceActiveFocus()
            }
            ScrollView {
                Layout.fillWidth: true
                Layout.preferredHeight: 80
                TextArea {
                    id: detailsField
                    objectName: "kanbanNewDetails"
                    wrapMode: TextArea.Wrap
                    placeholderText: qsTr("Details (optional)")
                }
            }

            Label { text: qsTr("Who Does It"); font.bold: true; Layout.topMargin: 6 }
            Flow {
                Layout.fillWidth: true
                spacing: 6
                Repeater {
                    // The board's default bot first, then every bot, then No One Yet.
                    model: {
                        const list = sheet.kanban.profiles.slice()
                        const first = list.findIndex(p => p.profile === sheet.kanban.defaultAssignee)
                        if (first > 0)
                            list.unshift(list.splice(first, 1)[0])
                        return list.concat([{ profile: "", name: qsTr("No One Yet"), head: "" }])
                    }
                    delegate: AbstractButton {
                        id: who
                        required property var modelData
                        required property int index
                        objectName: "kanbanWho-" + index
                        readonly property bool chosen: sheet.assignee === modelData.profile
                        width: 76
                        height: 76
                        Accessible.name: modelData.name
                        onClicked: sheet.assignee = modelData.profile
                        background: Rectangle {
                            radius: theme.radius
                            color: who.chosen ? Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.16) : "transparent"
                            border.color: who.chosen ? theme.accent : "transparent"
                        }
                        contentItem: ColumnLayout {
                            spacing: 2
                            Item {
                                Layout.alignment: Qt.AlignHCenter
                                width: 44
                                height: 44
                                Image {
                                    anchors.fill: parent
                                    visible: who.modelData.head.length > 0
                                    source: who.modelData.head.length > 0 ? who.modelData.head + (theme.light ? "" : "&dark=1") : ""
                                    sourceSize: Qt.size(88, 88)
                                    asynchronous: true
                                }
                                Rectangle {
                                    anchors.fill: parent
                                    visible: who.modelData.head.length === 0
                                    color: "transparent"
                                    radius: 10
                                    border.color: theme.colors.muted
                                    border.width: 1.5
                                }
                            }
                            Label {
                                Layout.alignment: Qt.AlignHCenter
                                Layout.maximumWidth: 72
                                text: who.modelData.name
                                elide: Text.ElideRight
                                font.pixelSize: 12
                                color: who.chosen ? theme.accent : theme.foreground
                            }
                        }
                    }
                }
            }
            Label {
                visible: sheet.assignee.length === 0
                text: qsTr("The task waits until you assign it.")
                color: theme.colors.muted
                font.pixelSize: 12
            }

            Label { text: qsTr("Start In"); font.bold: true; Layout.topMargin: 6 }
            RowLayout {
                spacing: 6
                Repeater {
                    model: ["triage", "ready"]
                    delegate: Button {
                        required property string modelData
                        objectName: "kanbanStart-" + modelData
                        text: sheet.kanban.label(modelData)
                        checkable: true
                        checked: sheet.start === modelData
                        font.capitalization: Font.MixedCase
                        background: Rectangle {
                            implicitHeight: 32
                            implicitWidth: 90
                            radius: 16
                            color: parent.checked ? theme.accent : theme.colors.selection
                        }
                        contentItem: Label {
                            text: parent.text
                            horizontalAlignment: Text.AlignHCenter
                            color: parent.checked ? theme.background : theme.foreground
                        }
                        onClicked: sheet.start = modelData
                    }
                }
            }
            Label {
                objectName: "kanbanStartHelp"
                Layout.fillWidth: true
                text: sheet.kanban.help(sheet.start)
                color: theme.colors.muted
                font.pixelSize: 12
                wrapMode: Text.Wrap
            }

            ItemDelegate {
                objectName: "kanbanNewMore"
                Layout.topMargin: 6
                text: qsTr("More Options") + (sheet.more ? "  ▴" : "  ▾")
                onClicked: sheet.more = !sheet.more
            }
            GridLayout {
                visible: sheet.more
                Layout.fillWidth: true
                columns: 2
                columnSpacing: 12
                Label { text: qsTr("Priority") }
                RowLayout {
                    SpinBox {
                        id: priorityField
                        objectName: "kanbanNewPriority"
                        from: 0
                        to: 10
                        editable: true
                    }
                    Label {
                        text: qsTr("Higher goes first.")
                        color: theme.colors.muted
                        font.pixelSize: 12
                    }
                }
                Label { text: qsTr("Skills") }
                TextField {
                    id: skillsField
                    objectName: "kanbanNewSkills"
                    Layout.fillWidth: true
                    placeholderText: qsTr("translation, github")
                    inputMethodHints: Qt.ImhNoPredictiveText
                }
                Label { text: qsTr("Goal Mode") }
                Switch {
                    id: goalField
                    objectName: "kanbanNewGoal"
                }
                Label {
                    Layout.columnSpan: 2
                    Layout.fillWidth: true
                    text: qsTr("The bot keeps working until a judge agrees the task is done.")
                    color: theme.colors.muted
                    font.pixelSize: 12
                    wrapMode: Text.Wrap
                }
                Label {
                    Layout.columnSpan: 2
                    Layout.fillWidth: true
                    text: qsTr("The task uses this board’s workspace and the bot’s own model. Change those on the desktop board.")
                    color: theme.colors.muted
                    font.pixelSize: 12
                    wrapMode: Text.Wrap
                }
            }
        }
    }
}
