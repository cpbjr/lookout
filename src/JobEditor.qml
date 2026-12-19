// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// New Job and Edit Job (HQ's spec 3x-jobs §4.4, its redesign order): the bot, the prompt with its name beneath,
// the schedule, where results go, and the model. One page for both, with Create or Save.
Dialog {
    id: editor
    objectName: "jobEditor"
    readonly property var jobs: backend.jobs
    readonly property var state: jobs.editor
    readonly property bool editing: state.mode === "edit"
    // The working copy: what you type stays here until Create or Save.
    property string prompt: ""
    property string name: ""
    property string kind: "daily"
    property int hour: 9
    property int minute: 0
    property var days: [1]
    property int dayOfMonth: 1
    property string custom: ""
    property var deliver: ["local"]
    property string model: ""
    property string provider: ""
    readonly property var form: ({ prompt: prompt, name: name, kind: kind, hour: hour, minute: minute, days: days,
                                   dayOfMonth: dayOfMonth, custom: custom, deliver: deliver, model: model, provider: provider })
    readonly property var kinds: [
        { id: "daily", label: qsTr("Daily") }, { id: "weekdays", label: qsTr("Weekdays") }, { id: "weekly", label: qsTr("Weekly") },
        { id: "monthly", label: qsTr("Monthly") }, { id: "hourly", label: qsTr("Hourly") },
        { id: "quarter", label: qsTr("Every 15 minutes") }, { id: "custom", label: qsTr("Custom") }]
    readonly property var dayNames: [qsTr("Sun"), qsTr("Mon"), qsTr("Tue"), qsTr("Wed"), qsTr("Thu"), qsTr("Fri"), qsTr("Sat")]

    function load() {
        const f = state.form || {}
        prompt = f.prompt || ""
        name = f.name || ""
        kind = f.kind || "daily"
        hour = f.hour !== undefined ? f.hour : 9
        minute = f.minute !== undefined ? f.minute : 0
        days = f.days || [1]
        dayOfMonth = f.dayOfMonth || 1
        custom = f.custom || ""
        deliver = f.deliver || ["local"]
        model = f.model || ""
        provider = f.provider || ""
        promptField.text = prompt
        nameField.text = name
        customField.text = custom
    }
    function toggleDay(d) {
        const next = days.filter(x => x !== d)
        if (next.length === days.length)
            next.push(d)
        days = next
    }
    function toggleTarget(id, on) {
        let next = deliver.filter(x => x !== id)
        if (on) {
            if (id === "local")
                next = ["local"] // Run History Only is its own choice
            else
                next = next.filter(x => x !== "local").concat([id])
        }
        deliver = next.length > 0 ? next : ["local"]
    }

    Connections {
        target: jobs
        property bool wasOpen: false
        function onEditorChanged() {
            const open = jobs.editor.open === true
            if (open && !wasOpen) {
                editor.load()
                editor.open()
            } else if (!open && wasOpen) {
                editor.close()
            }
            wasOpen = open
        }
    }
    onClosed: if (state.open) jobs.endEdit()

    parent: Overlay.overlay
    anchors.centerIn: parent
    modal: true
    width: Math.min(parent ? parent.width - 48 : 560, 560)
    height: Math.min(parent ? parent.height - 48 : 720, 720)
    title: editing ? qsTr("Edit Job") : qsTr("New Job")
    background: Rectangle {
        color: theme.background
        border.color: theme.colors.selection
        radius: theme.radius
    }
    footer: DialogButtonBox {
        Button {
            text: qsTr("Cancel")
            flat: true
            font.capitalization: Font.MixedCase
            DialogButtonBox.buttonRole: DialogButtonBox.RejectRole
        }
        AccentButton {
            objectName: "jobEditorSave"
            text: editor.editing ? qsTr("Save") : qsTr("Create")
            enabled: !editor.state.saving
            // Saving is the backend's: the sheet stays until the gateway says yes.
            onClicked: jobs.save(editor.form)
        }
    }

    ScrollView {
        anchors.fill: parent
        contentWidth: availableWidth
        ColumnLayout {
            width: parent.width
            spacing: 8

            Label {
                objectName: "jobEditorError"
                visible: (editor.state.error || "").length > 0
                Layout.fillWidth: true
                text: editor.state.error || ""
                color: theme.colors.red
                wrapMode: Text.Wrap
            }

            // The bot it runs as, when there is more than one and the job is new.
            Label {
                visible: !editor.editing && backend.bots.count > 1
                text: qsTr("Bot")
                font.bold: true
            }
            ComboBox {
                objectName: "jobEditorBot"
                visible: !editor.editing && backend.bots.count > 1
                Layout.fillWidth: true
                model: backend.bots
                textRole: "name"
                valueRole: "profile"
                Component.onCompleted: currentIndex = Math.max(0, indexOfValue(editor.state.profile || "default"))
                onActivated: jobs.beginNew(currentValue)
            }

            Label { text: qsTr("Prompt"); font.bold: true }
            ScrollView {
                Layout.fillWidth: true
                Layout.preferredHeight: 100
                TextArea {
                    id: promptField
                    objectName: "jobEditorPrompt"
                    wrapMode: TextArea.Wrap
                    placeholderText: qsTr("Summarize my unread Slack threads and email me the top 5...")
                    onTextChanged: editor.prompt = text
                }
            }
            TextField {
                id: nameField
                objectName: "jobEditorName"
                Layout.fillWidth: true
                maximumLength: 120
                placeholderText: editor.prompt.trim().length > 0 ? editor.prompt.trim().substring(0, 50) : qsTr("Name (optional)")
                onTextChanged: editor.name = text
            }

            Label { text: qsTr("Schedule"); font.bold: true; Layout.topMargin: 6 }
            Flow {
                Layout.fillWidth: true
                spacing: 6
                Repeater {
                    model: editor.kinds
                    delegate: Button {
                        required property var modelData
                        objectName: "jobKind-" + modelData.id
                        text: modelData.label
                        checkable: true
                        // The chosen one filled, as HQ's chips.
                        background: Rectangle {
                            implicitHeight: 32
                            radius: 16
                            color: parent.checked ? theme.accent : theme.colors.selection
                        }
                        contentItem: Label {
                            text: parent.text
                            horizontalAlignment: Text.AlignHCenter
                            leftPadding: 6
                            rightPadding: 6
                            color: parent.checked ? theme.background : theme.foreground
                        }
                        checked: editor.kind === modelData.id
                        font.capitalization: Font.MixedCase
                        onClicked: editor.kind = modelData.id
                    }
                }
            }
            Flow {
                visible: editor.kind === "weekly"
                Layout.fillWidth: true
                spacing: 4
                Repeater {
                    model: 7
                    delegate: Button {
                        required property int index
                        objectName: "jobDay-" + index
                        text: editor.dayNames[index]
                        checkable: true
                        // The chosen one filled, as HQ's chips.
                        background: Rectangle {
                            implicitHeight: 32
                            radius: 16
                            color: parent.checked ? theme.accent : theme.colors.selection
                        }
                        contentItem: Label {
                            text: parent.text
                            horizontalAlignment: Text.AlignHCenter
                            leftPadding: 6
                            rightPadding: 6
                            color: parent.checked ? theme.background : theme.foreground
                        }
                        checked: editor.days.indexOf(index) >= 0
                        font.capitalization: Font.MixedCase
                        onClicked: editor.toggleDay(index)
                    }
                }
            }
            RowLayout {
                visible: ["daily", "weekdays", "weekly", "monthly", "hourly"].indexOf(editor.kind) >= 0
                spacing: 8
                Label {
                    text: editor.kind === "hourly" ? qsTr("Minutes Past the Hour") : qsTr("Time")
                    color: theme.colors.muted
                }
                SpinBox {
                    objectName: "jobEditorHour"
                    visible: editor.kind !== "hourly"
                    from: 0
                    to: 23
                    value: editor.hour
                    onValueModified: editor.hour = value
                }
                SpinBox {
                    objectName: "jobEditorMinute"
                    from: 0
                    to: 59
                    value: editor.minute
                    textFromValue: (v) => (v < 10 ? "0" : "") + v
                    onValueModified: editor.minute = value
                }
                Label {
                    visible: editor.kind === "monthly"
                    text: qsTr("Day of the Month")
                    color: theme.colors.muted
                }
                SpinBox {
                    objectName: "jobEditorDay"
                    visible: editor.kind === "monthly"
                    from: 1
                    to: 31
                    value: editor.dayOfMonth
                    onValueModified: editor.dayOfMonth = value
                }
            }
            TextField {
                id: customField
                objectName: "jobEditorCustom"
                visible: editor.kind === "custom"
                Layout.fillWidth: true
                placeholderText: qsTr("0 9 * * * or weekdays at 9am")
                onTextChanged: editor.custom = text
            }
            Label {
                objectName: "jobEditorSummary"
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: theme.colors.muted
                text: editor.kind === "custom"
                      ? qsTr("Cron expression, or phrases like \"every hour\" or \"weekdays at 9am\".")
                      : jobs.scheduleSummary(editor.form) + (editor.kind === "monthly" && editor.dayOfMonth > 28
                            ? " " + qsTr("Months without day %1 skip this run.").arg(editor.dayOfMonth) : "")
            }
            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: theme.colors.muted
                font.pixelSize: 12
                text: qsTr("Times follow the clock on the computer running Hermes.")
            }

            Label { text: qsTr("Send Results To"); font.bold: true; Layout.topMargin: 6 }
            Repeater {
                model: editor.state.targets || []
                delegate: CheckBox {
                    required property int index
                    required property var modelData
                    objectName: "jobTarget-" + index
                    text: modelData.homeSet ? modelData.name : qsTr("%1 — set a home channel first").arg(modelData.name)
                    enabled: modelData.homeSet
                    checked: editor.deliver.indexOf(modelData.id) >= 0
                    onToggled: editor.toggleTarget(modelData.id, checked)
                }
            }

            Label { text: qsTr("Model"); font.bold: true; Layout.topMargin: 6 }
            ComboBox {
                id: modelBox
                objectName: "jobEditorModel"
                Layout.fillWidth: true
                model: editor.state.models || []
                textRole: "label"
                function pick() {
                    const list = editor.state.models || []
                    for (let i = 0; i < list.length; ++i)
                        if (list[i].model === editor.model && list[i].provider === editor.provider)
                            return i
                    return 0
                }
                currentIndex: pick()
                onActivated: (i) => {
                    const choice = (editor.state.models || [])[i]
                    editor.model = choice ? choice.model : ""
                    editor.provider = choice ? choice.provider : ""
                }
            }
        }
    }
}
