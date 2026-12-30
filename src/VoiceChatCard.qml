// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// A live voice chat kept in the chat (HQ's VoiceChatRecord): one line, "Voice Chat · 4:12", that opens on the words.
Rectangle {
    id: card
    property var record: ({})
    property string name: ""
    property bool open: false
    objectName: name
    radius: theme.radius
    color: theme.colors.selection
    implicitWidth: 300
    implicitHeight: column.implicitHeight + 16

    ColumnLayout {
        id: column
        anchors.fill: parent
        anchors.margins: 8
        spacing: 6

        RowLayout {
            Layout.fillWidth: true
            spacing: 10
            Row {
                spacing: 2
                Layout.alignment: Qt.AlignVCenter
                Repeater {
                    model: [6, 12, 18, 10, 16, 8, 12]
                    delegate: Rectangle {
                        required property int modelData
                        width: 3
                        height: modelData
                        radius: 1.5
                        anchors.verticalCenter: parent.verticalCenter
                        color: theme.colors.muted
                    }
                }
            }
            Label {
                objectName: card.name + "-title"
                Layout.fillWidth: true
                text: card.record.title || ""
                font.bold: true
                elide: Text.ElideRight
            }
            Label {
                text: card.open ? "▴" : "▾"
                color: theme.colors.muted
            }
        }
        Label {
            objectName: card.name + "-words"
            Layout.fillWidth: true
            visible: card.open
            text: card.record.words || ""
            wrapMode: Text.Wrap
            textFormat: Text.PlainText
        }
    }
    TapHandler {
        onTapped: card.open = !card.open
    }
    Accessible.role: Accessible.Button
    Accessible.name: card.record.title || ""
    Accessible.onPressAction: card.open = !card.open
}
