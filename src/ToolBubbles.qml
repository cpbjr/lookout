// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Bubbles (spec 1x-activity, §10.2): a run of tool calls as a bubble, a line for each call in Hermes's own Telegram
// words ("🔍 Searching the web for kv cache"), a command or code under its line as a block of two lines at most.
// Past eight lines, the newest seven under "⋯ N earlier steps". A line opens its step.
Rectangle {
    id: bubble
    property var part: ({})
    property string name: ""
    property bool showAll: false
    readonly property var lines: part.lines || []
    readonly property int earlier: showAll ? 0 : (part.earlier || 0)
    signal openStep(var step)

    objectName: name
    implicitHeight: column.implicitHeight + 16
    radius: theme.radius * 2
    color: theme.colors.selection

    ColumnLayout {
        id: column
        anchors.fill: parent
        anchors.topMargin: 8
        anchors.bottomMargin: 8
        anchors.leftMargin: 12
        anchors.rightMargin: 12
        spacing: 2

        ItemDelegate {
            visible: bubble.earlier > 0
            objectName: bubble.name + "-earlier"
            Layout.fillWidth: true
            padding: 2
            leftPadding: 0
            text: qsTr("⋯ %n earlier steps", "", bubble.earlier)
            palette.buttonText: theme.accent
            background: null
            onClicked: bubble.showAll = true
        }
        Repeater {
            model: bubble.lines.slice(bubble.earlier)
            delegate: ItemDelegate {
                id: lineRow
                required property var modelData
                required property int index
                objectName: bubble.name + "-line-" + index
                Layout.fillWidth: true
                padding: 2
                leftPadding: 0
                enabled: !modelData.running
                hoverEnabled: true
                onClicked: bubble.openStep(modelData.step)
                background: Rectangle {
                    radius: theme.radius
                    color: lineRow.hovered ? Qt.darker(theme.colors.selection, 1.08) : "transparent"
                }
                contentItem: ColumnLayout {
                    spacing: 2
                    RowLayout {
                        spacing: 6
                        Label {
                            Layout.fillWidth: true
                            text: lineRow.modelData.emoji + " " + lineRow.modelData.text
                            color: lineRow.modelData.failed ? theme.colors.red : theme.foreground
                            elide: Text.ElideRight
                            textFormat: Text.PlainText
                            // A call under way pulses gently.
                            SequentialAnimation on opacity {
                                running: !!lineRow.modelData.running && !lineRow.modelData.code
                                loops: Animation.Infinite
                                NumberAnimation { to: 0.45; duration: 700; easing.type: Easing.InOutQuad }
                                NumberAnimation { to: 1; duration: 700; easing.type: Easing.InOutQuad }
                            }
                        }
                        Label {
                            visible: !!lineRow.modelData.failed
                            text: lineRow.modelData.exit !== undefined && lineRow.modelData.exit !== null && lineRow.modelData.exit !== 0
                                  ? qsTr("Failed · Exit %1").arg(lineRow.modelData.exit) : qsTr("Failed")
                            color: theme.colors.red
                            font.pixelSize: 12
                        }
                    }
                    // A command or code, as a block: the accent bar, what it is, and two lines of it.
                    Rectangle {
                        visible: (lineRow.modelData.code || "").length > 0
                        Layout.fillWidth: true
                        Layout.topMargin: 4
                        implicitHeight: code.implicitHeight + 10
                        radius: 6
                        color: Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.1)
                        Rectangle {
                            width: 3
                            anchors.top: parent.top
                            anchors.bottom: parent.bottom
                            anchors.left: parent.left
                            radius: 1.5
                            color: theme.accent
                        }
                        ColumnLayout {
                            id: code
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.top: parent.top
                            anchors.leftMargin: 12
                            anchors.rightMargin: 10
                            anchors.topMargin: 4
                            spacing: 2
                            RowLayout {
                                spacing: 24
                                Label {
                                    text: lineRow.modelData.emoji === "🐍" ? "Python" : qsTr("Shell")
                                    color: theme.accent
                                    font.bold: true
                                    font.pixelSize: 12
                                }
                                Label {
                                    text: "</>"
                                    color: theme.accent
                                    font.family: "monospace"
                                    font.pixelSize: 11
                                }
                            }
                            Label {
                                Layout.fillWidth: true
                                text: lineRow.modelData.code || ""
                                color: theme.foreground
                                font.family: "monospace"
                                wrapMode: Text.WrapAnywhere
                                maximumLineCount: 2
                                elide: Text.ElideRight
                                textFormat: Text.PlainText
                                SequentialAnimation on opacity {
                                    running: !!lineRow.modelData.running
                                    loops: Animation.Infinite
                                    NumberAnimation { to: 0.45; duration: 700; easing.type: Easing.InOutQuad }
                                    NumberAnimation { to: 1; duration: 700; easing.type: Easing.InOutQuad }
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}
