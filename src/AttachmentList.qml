// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// The photos and files a sent message carried: photos as pictures, files as named chips. Either opens on
// this computer when pressed (spec 1x-attachments, §7).
Flow {
    id: list
    property var items: []
    property string name: ""
    property bool mine: true
    spacing: 6
    layoutDirection: mine ? Qt.RightToLeft : Qt.LeftToRight

    Repeater {
        model: list.items
        delegate: Loader {
            id: entry
            required property var modelData
            required property int index
            objectName: list.name + "-" + index
            sourceComponent: modelData.kind === "image" ? photoTile : fileChip

            Component {
                id: photoTile
                Rectangle {
                    width: picture.status === Image.Ready ? picture.paintedWidth : 160
                    height: picture.status === Image.Ready ? picture.paintedHeight : 120
                    radius: theme.radius
                    color: theme.colors.selection
                    clip: true
                    Image {
                        id: picture
                        anchors.centerIn: parent
                        source: entry.modelData.url || ""
                        sourceSize: Qt.size(480, 480)
                        // Never drawn bigger than it is.
                        width: Math.min(240, Math.max(implicitWidth, 1))
                        height: Math.min(240, Math.max(implicitHeight, 1))
                        fillMode: Image.PreserveAspectFit
                        asynchronous: true
                    }
                    Label {
                        anchors.centerIn: parent
                        width: parent.width - 16
                        visible: picture.status !== Image.Ready
                        horizontalAlignment: Text.AlignHCenter
                        wrapMode: Text.Wrap
                        color: theme.colors.muted
                        text: picture.status === Image.Loading ? qsTr("Loading photo…") : qsTr("Photo not available")
                    }
                    TapHandler { onTapped: backend.openAttachment(entry.modelData.path || "", entry.modelData.local || "", entry.modelData.name) }
                    HoverHandler { cursorShape: Qt.PointingHandCursor }
                    ToolTip.visible: hover.hovered
                    ToolTip.text: entry.modelData.name
                    HoverHandler { id: hover }
                }
            }
            Component {
                id: fileChip
                Rectangle {
                    readonly property bool isLink: entry.modelData.kind === "link"
                    readonly property bool isFolder: entry.modelData.kind === "folder"
                    implicitWidth: Math.min(fileName.implicitWidth + 20, 300)
                    implicitHeight: fileName.implicitHeight + 12
                    radius: height / 2
                    color: theme.colors.selection
                    Label {
                        id: fileName
                        anchors.fill: parent
                        anchors.leftMargin: 10
                        anchors.rightMargin: 10
                        verticalAlignment: Text.AlignVCenter
                        elide: Text.ElideMiddle
                        text: fileChip.isLink ? "🔗 " + backend.linkDisplay(entry.modelData.name)
                            : fileChip.isFolder ? "📁 " + entry.modelData.name : "📄 " + entry.modelData.name
                    }
                    ToolTip.visible: fileChipHover.hovered && fileChip.isLink
                    ToolTip.text: entry.modelData.path || entry.modelData.name
                    readonly property string linkUrl: entry.modelData.path || entry.modelData.name
                    readonly property bool opens: fileChip.isLink ? backend.isWebLink(linkUrl) : !fileChip.isFolder
                    TapHandler {
                        enabled: fileChip.opens
                        onTapped: fileChip.isLink
                            ? Qt.openUrlExternally(fileChip.linkUrl)
                            : backend.openAttachment(entry.modelData.path || "", entry.modelData.local || "", entry.modelData.name)
                    }
                    HoverHandler { id: fileChipHover; cursorShape: fileChip.opens ? Qt.PointingHandCursor : Qt.ArrowCursor }
                }
            }
        }
    }
}
