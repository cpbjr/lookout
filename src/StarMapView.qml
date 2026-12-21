// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Lookout 1.0

// Star Map, under Settings (HQ's spec 3x-morepages §17): what a bot has learned, as stars by category or as a list.
// Drag to move, scroll or pinch to zoom, double-click a cluster to go to it, click a star to read it.
Item {
    id: page
    objectName: "starMapView"
    readonly property var map: backend.starMap

    // A star's own words, read-only.
    Dialog {
        id: nodeDialog
        objectName: "starMapNode"
        readonly property var node: page.map.node
        Connections {
            target: page.map
            function onNodeChanged() {
                if (page.map.node.id !== undefined && !nodeDialog.visible)
                    nodeDialog.open()
                else if (page.map.node.id === undefined && nodeDialog.visible)
                    nodeDialog.close()
            }
        }
        onClosed: if (page.map.node.id !== undefined) page.map.closeNode()
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(520, parent.width - 48)
        modal: true
        title: node.label || ""
        background: Rectangle { color: theme.background; border.color: theme.colors.selection; radius: theme.radius }
        contentItem: ColumnLayout {
            spacing: 8
            Label {
                objectName: "starMapNodeFacts"
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: theme.colors.muted
                text: [nodeDialog.node.kind, nodeDialog.node.category, nodeDialog.node.used, nodeDialog.node.state,
                       (nodeDialog.node.createdBy || "").length > 0 ? qsTr("Made by %1").arg(nodeDialog.node.createdBy) : ""]
                      .filter(part => (part || "").length > 0).join(" · ")
            }
            ScrollView {
                Layout.fillWidth: true
                Layout.preferredHeight: Math.min(nodeText.implicitHeight + 8, 360)
                contentWidth: availableWidth
                clip: true
                Label {
                    id: nodeText
                    objectName: "starMapNodeText"
                    width: parent.width
                    wrapMode: Text.Wrap
                    textFormat: Text.PlainText
                    color: nodeDialog.node.status === "ok" ? theme.foreground : theme.colors.muted
                    text: nodeDialog.node.status === "loading" ? qsTr("Loading…")
                        : nodeDialog.node.status === "failed" ? qsTr("Couldn’t load this.")
                        : nodeDialog.node.status === "missing" ? qsTr("This is no longer in the map.")
                        : nodeDialog.node.text || ""
                }
            }
            Button {
                Layout.alignment: Qt.AlignRight
                font.capitalization: Font.MixedCase
                text: qsTr("Done")
                onClicked: nodeDialog.close()
            }
        }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 4

        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: 8
            Layout.rightMargin: 16
            Layout.topMargin: 8
            Button {
                objectName: "starMapBack"
                flat: true
                font.capitalization: Font.MixedCase
                text: "‹  " + qsTr("Settings")
                onClicked: backend.settings.back()
            }
            Item { Layout.fillWidth: true }
            ComboBox {
                id: botPicker
                objectName: "starMapBot"
                visible: backend.bots.count > 1
                model: backend.bots
                textRole: "name"
                valueRole: "profile"
                Component.onCompleted: currentIndex = Math.max(0, indexOfValue(page.map.profile))
                onActivated: page.map.load(currentValue)
            }
            ComboBox {
                objectName: "starMapFilter"
                model: [{key: "all", name: qsTr("All")}, {key: "used", name: qsTr("Used")}, {key: "learned", name: qsTr("Learned")}]
                textRole: "name"
                valueRole: "key"
                onActivated: page.map.setFilter(currentValue)
            }
            Button {
                objectName: "starMapMap"
                checkable: true
                checked: page.map.mode === "map"
                font.capitalization: Font.MixedCase
                text: qsTr("Map")
                onClicked: page.map.setMode("map")
            }
            Button {
                objectName: "starMapList"
                checkable: true
                checked: page.map.mode === "list"
                font.capitalization: Font.MixedCase
                text: qsTr("List")
                onClicked: page.map.setMode("list")
            }
            Button {
                flat: true
                font.capitalization: Font.MixedCase
                text: qsTr("Refresh")
                enabled: !page.map.loading && backend.status === "connected"
                onClicked: page.map.refresh()
            }
        }
        Label {
            objectName: "starMapSubtitle"
            visible: page.map.loaded && page.map.error.length === 0 && !page.map.empty
            Layout.leftMargin: 16
            color: theme.colors.muted
            text: page.map.subtitle
        }

        // Loading, can't load, nothing yet.
        Label {
            visible: page.map.loading && !page.map.loaded
            Layout.leftMargin: 16
            color: theme.colors.muted
            text: qsTr("Loading…")
        }
        ColumnLayout {
            objectName: "starMapError"
            visible: page.map.error.length > 0
            Layout.leftMargin: 16
            Layout.rightMargin: 16
            Label { text: qsTr("Can’t Load Star Map"); font.bold: true }
            Label { Layout.fillWidth: true; wrapMode: Text.Wrap; color: theme.colors.muted; text: page.map.error }
            RowLayout {
                Button { font.capitalization: Font.MixedCase; text: qsTr("Try Again"); onClicked: page.map.refresh() }
                Button { flat: true; font.capitalization: Font.MixedCase; text: qsTr("Copy Details"); onClicked: page.map.copyDetails() }
            }
        }
        ColumnLayout {
            objectName: "starMapEmpty"
            visible: page.map.empty
            Layout.leftMargin: 16
            Layout.rightMargin: 16
            Label { text: qsTr("Nothing Learned Yet"); font.bold: true }
            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: theme.colors.muted
                text: qsTr("As Hermes builds skills and memories for your work, they appear here.")
            }
        }

        // The map.
        Item {
            visible: page.map.mode === "map" && page.map.loaded && page.map.error.length === 0 && !page.map.empty
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            StarMapCanvas {
                id: canvas
                objectName: "starMapCanvas"
                anchors.fill: parent
                page: backend.starMap
                palette: [theme.colors.blue, theme.colors.magenta, theme.colors.cyan, theme.colors.green,
                          theme.colors.yellow, theme.colors.orange, theme.colors.red]
                lineColor: theme.colors.muted
                textColor: theme.foreground
                ringColor: theme.foreground
            }
            MouseArea {
                id: drag
                anchors.fill: parent
                property point last
                property bool moved: false
                cursorShape: pressed && moved ? Qt.ClosedHandCursor : Qt.OpenHandCursor
                onPressed: (mouse) => { last = Qt.point(mouse.x, mouse.y); moved = false }
                onPositionChanged: (mouse) => {
                    const dx = mouse.x - last.x, dy = mouse.y - last.y
                    if (!moved && Math.abs(dx) + Math.abs(dy) < 4)
                        return
                    moved = true
                    canvas.pan(dx, dy)
                    last = Qt.point(mouse.x, mouse.y)
                }
                onClicked: (mouse) => {
                    if (moved)
                        return
                    const id = canvas.starAt(mouse.x, mouse.y)
                    if (id.length > 0)
                        page.map.openNode(id)
                }
                onDoubleClicked: (mouse) => canvas.zoomToCluster(mouse.x, mouse.y)
                onWheel: (wheel) => canvas.zoomBy(Math.pow(1.0015, wheel.angleDelta.y), wheel.x, wheel.y)
            }
            PinchHandler {
                target: null
                property real before: 1
                onActiveChanged: before = 1
                onActiveScaleChanged: {
                    canvas.zoomBy(activeScale / before, centroid.position.x, centroid.position.y)
                    before = activeScale
                }
            }
            Column {
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                anchors.margins: 12
                spacing: 4
                Button { objectName: "starMapZoomIn"; width: 36; text: "+"; onClicked: canvas.zoomBy(1.4, canvas.width / 2, canvas.height / 2) }
                Button { width: 36; text: "−"; onClicked: canvas.zoomBy(1 / 1.4, canvas.width / 2, canvas.height / 2) }
                Button { width: 36; text: "⤢"; ToolTip.visible: hovered; ToolTip.text: qsTr("Show the whole map"); onClicked: canvas.fit() }
            }
        }

        // The list: skills by category, then the memory cards.
        ScrollView {
            id: listScroll
            visible: page.map.mode === "list" && page.map.loaded && page.map.error.length === 0 && !page.map.empty
            Layout.fillWidth: true
            Layout.fillHeight: true
            contentWidth: availableWidth
            ColumnLayout {
                width: listScroll.availableWidth
                spacing: 2
                // One flat list: a Repeater inside a Repeater's delegate breaks the layout when the list changes.
                Repeater {
                    model: page.map.rows
                    delegate: ItemDelegate {
                        required property var modelData
                        required property int index
                        objectName: modelData.header ? "starMapHeader-" + index : "starMapRow-" + index
                        Layout.fillWidth: true
                        Layout.topMargin: modelData.header && index > 0 ? 8 : 0
                        enabled: !modelData.header
                        leftPadding: 16
                        rightPadding: 16
                        topPadding: 4
                        bottomPadding: 4
                        onClicked: page.map.openNode(modelData.id)
                        contentItem: RowLayout {
                            Label {
                                Layout.fillWidth: true
                                elide: Text.ElideRight
                                text: modelData.header ? modelData.text : (modelData.pinned ? "📌 " : "") + modelData.label
                                color: modelData.header ? theme.colors.muted : theme.foreground
                                font.bold: modelData.header
                            }
                            Label { visible: !modelData.header; text: modelData.used || ""; color: theme.colors.muted }
                        }
                    }
                }
                Label {
                    visible: page.map.memory.length > 0
                    Layout.leftMargin: 16
                    Layout.topMargin: 16
                    color: theme.colors.muted
                    font.bold: true
                    font.pixelSize: 12
                    text: qsTr("Memory")
                }
                Repeater {
                    model: page.map.memory
                    delegate: Rectangle {
                        required property var modelData
                        required property int index
                        objectName: "starMapCard-" + index
                        property bool open: false
                        Layout.fillWidth: true
                        Layout.leftMargin: 16
                        Layout.rightMargin: 16
                        Layout.topMargin: 6
                        implicitHeight: card.implicitHeight + 16
                        radius: theme.radius
                        color: "transparent"
                        border.color: theme.colors.selection
                        ColumnLayout {
                            id: card
                            anchors.fill: parent
                            anchors.margins: 8
                            spacing: 4
                            Label { visible: modelData.title.length > 0; text: modelData.title; font.bold: true; Layout.fillWidth: true; wrapMode: Text.Wrap }
                            Label {
                                Layout.fillWidth: true
                                wrapMode: Text.Wrap
                                textFormat: Text.PlainText
                                maximumLineCount: parent.parent.open ? 100000 : 4
                                elide: Text.ElideRight
                                text: modelData.body
                            }
                            Button {
                                visible: modelData.folds
                                flat: true
                                font.capitalization: Font.MixedCase
                                text: parent.parent.open ? qsTr("Show Less") : qsTr("Show More")
                                onClicked: parent.parent.open = !parent.parent.open
                            }
                        }
                    }
                }
                Item { Layout.preferredHeight: 16 }
            }
        }
    }
}
