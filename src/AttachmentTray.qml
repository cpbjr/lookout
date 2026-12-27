// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// What goes with the next message, above the composer. Each goes up to the gateway as soon as it's here;
// the message can go once they're all up (spec 1x-attachments, §4).
Flow {
    id: tray
    objectName: "attachmentTray"
    spacing: 8

    Repeater {
        model: backend.tray
        delegate: Rectangle {
            id: tile
            required property string draftId
            required property string kind
            required property string name
            required property string uploadState
            required property string error
            required property string localUrl
            required property int index
            objectName: "trayItem-" + index
            readonly property bool failed: uploadState === "failed"
            width: kind === "link" || kind === "folder" ? 112 : 96
            height: 96
            radius: theme.radius
            color: theme.colors.selection
            border.color: failed ? theme.colors.red : "transparent"
            border.width: 2
            clip: true

            Image {
                anchors.fill: parent
                visible: tile.kind === "image"
                source: tile.kind === "image" ? tile.localUrl : ""
                sourceSize: Qt.size(192, 192)
                fillMode: Image.PreserveAspectCrop
                asynchronous: true
                opacity: tile.uploadState === "uploaded" ? 1 : 0.5
            }
            Label {
                anchors.fill: parent
                anchors.margins: 8
                visible: tile.kind !== "image"
                horizontalAlignment: Text.AlignHCenter
                verticalAlignment: Text.AlignVCenter
                wrapMode: Text.WrapAnywhere
                maximumLineCount: 4
                elide: Text.ElideRight
                text: (tile.kind === "link" ? "🔗\n" + backend.linkDisplay(tile.name)
                       : tile.kind === "folder" ? "📁\n" + tile.name : "📄\n" + tile.name)
            }
            // Where it is on its way up, in words.
            Label {
                objectName: "trayState-" + tile.index
                anchors.bottom: parent.bottom
                anchors.left: parent.left
                anchors.right: parent.right
                visible: tile.uploadState !== "uploaded"
                padding: 2
                horizontalAlignment: Text.AlignHCenter
                font.pixelSize: 11
                elide: Text.ElideRight
                color: tile.failed ? theme.colors.red : theme.colors.muted
                background: Rectangle { color: theme.background; opacity: 0.85 }
                text: tile.failed ? qsTr("Retry") : tile.uploadState === "waiting" ? qsTr("Waiting") : qsTr("Uploading…")
                TapHandler {
                    enabled: tile.failed
                    onTapped: backend.retryAttachment(tile.draftId)
                }
            }
            ToolTip.visible: hover.hovered
            ToolTip.text: tile.failed ? tile.error
                : tile.uploadState === "waiting" ? qsTr("Goes up once the chat is connected again.") : tile.name
            HoverHandler { id: hover }

            RoundButton {
                objectName: "trayRemove-" + tile.index
                anchors.top: parent.top
                anchors.right: parent.right
                anchors.margins: 2
                width: 24
                height: 24
                padding: 0
                focusPolicy: Qt.NoFocus
                text: "×"
                Accessible.name: qsTr("Remove %1").arg(tile.name)
                onClicked: backend.removeAttachment(tile.draftId)
            }
        }
    }
}
