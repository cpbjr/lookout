// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// One quiet row for a run of tool calls ("Ran 2 commands, explored app.ts"), a file edit, or a thought
// (HQ's spec 03, §8.4, and spec 1x-activity, §9). A run opens to list its steps; a step, or a run of
// one, opens its details; a thought opens to its words. One Line's line (spec 1x-activity, §10.7) is a run of
// all a reply's steps, "Worked for 42s · 5 steps", that opens on its thinking and then every step.
ColumnLayout {
    id: run
    property var part: ({})
    property string name: ""
    property bool expanded: false
    readonly property bool thought: part.kind === "thought"
    readonly property bool line: part.kind === "line"
    readonly property var steps: part.steps || []
    readonly property string lineThought: line ? (part.thought || "") : ""
    signal openStep(var step)

    spacing: 2

    function activate() {
        if (!thought && steps.length === 1 && lineThought.length === 0)
            openStep(steps[0])
        else if (thought ? (part.text || "").length > 0 : steps.length > 1 || lineThought.length > 0)
            expanded = !expanded
    }

    ItemDelegate {
        id: header
        objectName: run.name
        Layout.fillWidth: true
        padding: 4
        leftPadding: 0
        hoverEnabled: true
        onClicked: run.activate()
        background: Rectangle {
            radius: theme.radius
            color: header.hovered ? theme.colors.selection : "transparent"
        }
        contentItem: RowLayout {
            spacing: 6
            Label {
                text: run.expanded ? "▾" : "▸"
                color: theme.colors.muted
            }
            Label {
                id: title
                Layout.fillWidth: true
                text: run.part.title || ""
                color: theme.colors.muted
                elide: Text.ElideRight
                textFormat: Text.PlainText
                // Work under way pulses gently.
                SequentialAnimation on opacity {
                    running: !!run.part.running
                    loops: Animation.Infinite
                    onRunningChanged: if (!running) title.opacity = 1
                    NumberAnimation { to: 0.45; duration: 700; easing.type: Easing.InOutQuad }
                    NumberAnimation { to: 1; duration: 700; easing.type: Easing.InOutQuad }
                }
            }
            Label {
                visible: run.line ? run.part.failed > 0 : !!run.part.failed && run.steps.length === 1
                text: run.line ? qsTr("%n Failed", "", run.part.failed || 0) : qsTr("Failed")
                color: theme.colors.red
            }
        }
    }

    // A thought's words, and the thinking on top of One Line's steps.
    Label {
        visible: run.line && run.expanded && run.lineThought.length > 0
        Layout.fillWidth: true
        Layout.leftMargin: 18
        text: run.lineThought
        color: theme.colors.muted
        wrapMode: Text.Wrap
        textFormat: Text.PlainText
    }
    Label {
        visible: run.thought && run.expanded
        Layout.fillWidth: true
        Layout.leftMargin: 18
        text: run.part.text || ""
        color: theme.colors.muted
        wrapMode: Text.Wrap
        textFormat: Text.PlainText
    }

    // A run's steps.
    Repeater {
        model: !run.thought && run.expanded ? run.steps : []
        delegate: ItemDelegate {
            id: stepRow
            required property var modelData
            required property int index
            objectName: run.name + "-step-" + index
            Layout.fillWidth: true
            Layout.leftMargin: 18
            padding: 3
            leftPadding: 0
            hoverEnabled: true
            onClicked: run.openStep(modelData)
            background: Rectangle {
                radius: theme.radius
                color: stepRow.hovered ? theme.colors.selection : "transparent"
            }
            contentItem: RowLayout {
                spacing: 6
                Label {
                    Layout.fillWidth: true
                    text: stepRow.modelData.title
                    color: theme.colors.muted
                    elide: Text.ElideRight
                    textFormat: Text.PlainText
                }
                Label {
                    visible: !!stepRow.modelData.failed
                    text: qsTr("Failed")
                    color: theme.colors.red
                }
            }
        }
    }
}
