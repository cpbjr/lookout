// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// The Artifacts page (HQ's spec 1x-pages §5): the pictures, files and links the bots made or shared, found in their
// recent chats. All, Images, Files and Links pick what shows; pictures sit in a grid, files and links in rows by day.
// A click opens one; its ⋯ (or a right-click) has Show in Chat and Copy Path or Copy Link.
Item {
    id: page
    objectName: "artifactsView"
    readonly property var artifacts: backend.artifacts
    readonly property bool nothing: artifacts.images.count === 0 && artifacts.rows.count === 0 && artifacts.unavailableCount === 0

    function openItem(key, kind, failed) {
        if (kind === "image") {
            viewer.show(key)
            return
        }
        artifacts.open(key)
    }

    Menu {
        id: itemMenu
        objectName: "artifactsMenu"
        property string key: ""
        function show(from, key, x, y) {
            itemMenu.key = key
            popup(from, x, y)
        }
        MenuItem {
            objectName: "artifactsShowInChat"
            text: qsTr("Show in Chat")
            onTriggered: artifacts.showInChat(itemMenu.key)
        }
        MenuItem {
            objectName: "artifactsCopy"
            text: itemMenu.key.length > 0 ? artifacts.copyWord(itemMenu.key) : qsTr("Copy Path")
            onTriggered: backend.copyText(artifacts.valueOf(itemMenu.key))
        }
        MenuItem {
            objectName: "artifactsPin"
            readonly property var info: itemMenu.key.length > 0 ? artifacts.recordInfo(itemMenu.key) : ({})
            readonly property bool pinned: info.value !== undefined && backend.tiles.isPinned(info.profile, info.value)
            visible: info.value !== undefined && !info.value.startsWith("data:")
            height: visible ? implicitHeight : 0
            text: pinned ? qsTr("Unpin Tile") : qsTr("Pin as Tile")
            onTriggered: pinned ? backend.tiles.unpinValue(info.profile, info.value) : backend.tiles.pin(info)
        }
        MenuSeparator {}
        MenuItem {
            objectName: "artifactsRemove"
            text: qsTr("Remove…")
            onTriggered: removeDialog.ask(itemMenu.key)
        }
    }

    // Remove asks first: what goes, what stays, and that it can't be undone.
    Dialog {
        id: removeDialog
        objectName: "artifactsRemoveDialog"
        property string key: ""
        function ask(key) {
            removeDialog.key = key
            removeDialog.title = artifacts.removeTitle(key)
            open()
        }
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        background: Rectangle {
            color: theme.background
            border.color: theme.colors.selection
            radius: theme.radius
        }
        contentItem: ColumnLayout {
            spacing: 12
            Label {
                Layout.preferredWidth: 380
                wrapMode: Text.Wrap
                text: artifacts.removeMessage()
            }
            RowLayout {
                Layout.alignment: Qt.AlignRight
                Button {
                    flat: true
                    font.capitalization: Font.MixedCase
                    text: qsTr("Cancel")
                    onClicked: removeDialog.close()
                }
                Button {
                    objectName: "artifactsRemoveConfirm"
                    font.capitalization: Font.MixedCase
                    text: qsTr("Remove Artifact")
                    palette.buttonText: theme.colors.red
                    onClicked: {
                        removeDialog.close()
                        artifacts.remove(removeDialog.key)
                    }
                }
            }
        }
    }

    // A picture, as big as the window lets it be.
    Dialog {
        id: viewer
        objectName: "artifactsViewer"
        property string key: ""
        property var row: ({})
        function show(key) {
            viewer.key = key
            viewer.row = artifacts.imageInfo(key)
            artifacts.preview(key)
            open()
        }
        onOpened: viewerContent.forceActiveFocus()
        Connections {
            target: page.artifacts.images
            // The picture's preview landed, or failed, while it shows.
            function onDataChanged() {
                if (viewer.visible)
                    viewer.row = page.artifacts.imageInfo(viewer.key)
            }
        }
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        width: parent ? parent.width - 40 : 800
        height: parent ? parent.height - 40 : 600
        padding: 12
        title: viewer.row.label || ""
        background: Rectangle {
            color: theme.background
            border.color: theme.colors.selection
            radius: theme.radius
        }
        header: RowLayout {
            spacing: 8
            Label {
                Layout.leftMargin: 16
                Layout.topMargin: 12
                Layout.fillWidth: true
                text: viewer.row.label || ""
                elide: Text.ElideMiddle
                font.bold: true
            }
            Button {
                objectName: "artifactsViewerPrevious"
                Layout.topMargin: 8
                flat: true
                font.capitalization: Font.MixedCase
                visible: artifacts.images.count > 1
                enabled: artifacts.imageNeighbor(viewer.key, -1).length > 0
                text: "‹"
                Accessible.name: qsTr("Previous image")
                onClicked: viewer.show(artifacts.imageNeighbor(viewer.key, -1))
            }
            Button {
                objectName: "artifactsViewerNext"
                Layout.topMargin: 8
                flat: true
                font.capitalization: Font.MixedCase
                visible: artifacts.images.count > 1
                enabled: artifacts.imageNeighbor(viewer.key, 1).length > 0
                text: "›"
                Accessible.name: qsTr("Next image")
                onClicked: viewer.show(artifacts.imageNeighbor(viewer.key, 1))
            }
            Button {
                objectName: "artifactsViewerOpen"
                Layout.topMargin: 8
                flat: true
                font.capitalization: Font.MixedCase
                text: qsTr("Open")
                onClicked: artifacts.open(viewer.key)
            }
            Button {
                Layout.topMargin: 8
                flat: true
                font.capitalization: Font.MixedCase
                text: qsTr("Show in Chat")
                onClicked: {
                    viewer.close()
                    artifacts.showInChat(viewer.key)
                }
            }
            Button {
                objectName: "artifactsViewerDone"
                Layout.topMargin: 8
                Layout.rightMargin: 8
                font.capitalization: Font.MixedCase
                text: qsTr("Done")
                onClicked: viewer.close()
            }
        }
        contentItem: Item {
            id: viewerContent
            focus: true
            Keys.onLeftPressed: {
                const previous = artifacts.imageNeighbor(viewer.key, -1)
                if (previous.length > 0)
                    viewer.show(previous)
            }
            Keys.onRightPressed: {
                const next = artifacts.imageNeighbor(viewer.key, 1)
                if (next.length > 0)
                    viewer.show(next)
            }
            Image {
                anchors.fill: parent
                visible: (viewer.row.source || "").length > 0
                source: viewer.row.source || ""
                fillMode: Image.PreserveAspectFit
                asynchronous: true
            }
            Label {
                objectName: "artifactsViewerFailed"
                anchors.centerIn: parent
                width: Math.min(parent.width, 420)
                visible: (viewer.row.source || "").length === 0
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                color: theme.colors.muted
                text: (viewer.row.failed || "").length > 0 ? viewer.row.failed : qsTr("Loading the picture…")
            }
        }
    }

    // A text file, read only. Markdown shows as written or as drawn.
    Dialog {
        id: textSheet
        objectName: "artifactsText"
        readonly property var t: artifacts.text
        property bool source: false
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        width: Math.min(parent ? parent.width - 40 : 760, 760)
        height: parent ? parent.height - 40 : 700
        padding: 12
        onClosed: {
            source = false
            artifacts.closeText()
        }
        background: Rectangle {
            color: theme.background
            border.color: theme.colors.selection
            radius: theme.radius
        }
        Connections {
            target: page.artifacts
            function onTextChanged() {
                if (page.artifacts.text.key !== undefined && !textSheet.visible)
                    textSheet.open()
                else if (page.artifacts.text.key === undefined && textSheet.visible)
                    textSheet.close()
            }
        }
        header: RowLayout {
            spacing: 8
            Label {
                objectName: "artifactsTextName"
                Layout.leftMargin: 16
                Layout.topMargin: 12
                Layout.fillWidth: true
                text: textSheet.t.name || ""
                elide: Text.ElideMiddle
                font.bold: true
            }
            TabBar {
                objectName: "artifactsTextMode"
                Layout.topMargin: 8
                visible: !!textSheet.t.markdown
                currentIndex: textSheet.source ? 1 : 0
                TabButton {
                    text: qsTr("Preview")
                    width: implicitWidth
                    font.capitalization: Font.MixedCase
                    onClicked: textSheet.source = false
                }
                TabButton {
                    text: qsTr("Source")
                    width: implicitWidth
                    font.capitalization: Font.MixedCase
                    onClicked: textSheet.source = true
                }
            }
            Button {
                objectName: "artifactsTextDone"
                Layout.topMargin: 8
                Layout.rightMargin: 8
                font.capitalization: Font.MixedCase
                text: qsTr("Done")
                onClicked: textSheet.close()
            }
        }
        contentItem: Item {
          // A CSV or TSV file, or an Excel workbook, as a grid; any other text as it is.
          SheetGrid {
            anchors.fill: parent
            name: "artifactsSheet"
            visible: !!textSheet.t.sheet && !!textSheet.t.sheet.headers
            sheet: textSheet.t.sheet || ({})
            book: textSheet.t.workbook || []
          }
          ScrollView {
            anchors.fill: parent
            visible: !(textSheet.t.sheet && textSheet.t.sheet.headers)
            clip: true
            TextArea {
                objectName: "artifactsTextBody"
                readOnly: true
                selectByMouse: true
                wrapMode: TextEdit.Wrap
                textFormat: textSheet.t.markdown && !textSheet.source ? TextEdit.MarkdownText : TextEdit.PlainText
                font.family: textSheet.t.markdown && !textSheet.source ? Qt.application.font.family : "monospace"
                font.pixelSize: textSheet.t.markdown && !textSheet.source ? Qt.application.font.pixelSize : 13
                text: textSheet.t.body || ""
                background: null
            }
          }
        }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 8

        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: 16
            Layout.rightMargin: 8
            Label {
                objectName: "artifactsCount"
                text: qsTr("%n Items", "", artifacts.total)
                color: theme.colors.muted
            }
            TextField {
                objectName: "artifactsSearch"
                Layout.fillWidth: true
                Layout.leftMargin: 8
                placeholderText: qsTr("Search Artifacts")
                selectByMouse: true
                text: artifacts.search
                onTextEdited: artifacts.search = text
                Keys.onEscapePressed: (event) => {
                    if (text.length > 0) {
                        artifacts.search = ""
                        event.accepted = true
                    } else {
                        event.accepted = false
                    }
                }
            }
            BusyIndicator {
                Layout.preferredWidth: 22
                Layout.preferredHeight: 22
                visible: artifacts.loading && !page.nothing
                running: visible
            }
            Button {
                objectName: "artifactsRefresh"
                flat: true
                focusPolicy: Qt.NoFocus
                text: "⟳"
                enabled: backend.status === "connected" && !artifacts.loading
                Accessible.name: qsTr("Refresh")
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Refresh")
                onClicked: artifacts.refresh()
            }
        }

        // All · Images · Files · Links.
        Row {
            objectName: "artifactsSegments"
            Layout.leftMargin: 16
            spacing: 8
            Repeater {
                model: [
                    { key: "all", label: qsTr("All") },
                    { key: "images", label: qsTr("Images") },
                    { key: "files", label: qsTr("Files") },
                    { key: "links", label: qsTr("Links") }
                ]
                delegate: AbstractButton {
                    id: segment
                    required property var modelData
                    readonly property bool selected: artifacts.filter === modelData.key
                    objectName: "artifactsSegment-" + modelData.key
                    height: 32
                    leftPadding: 14
                    rightPadding: 14
                    Accessible.name: modelData.label
                    onClicked: artifacts.pickFilter(modelData.key)
                    background: Rectangle {
                        radius: height / 2
                        color: segment.selected ? Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.16) : theme.colors.selection
                    }
                    contentItem: Label {
                        text: segment.modelData.label
                        color: segment.selected ? theme.accent : theme.foreground
                        font.bold: segment.selected
                        verticalAlignment: Text.AlignVCenter
                    }
                }
            }
        }

        // Loading with nothing found yet, or nothing could be read.
        BusyIndicator {
            objectName: "artifactsLoading"
            Layout.alignment: Qt.AlignHCenter
            Layout.topMargin: 40
            visible: page.nothing && artifacts.loading
            running: visible
        }
        ColumnLayout {
            objectName: "artifactsError"
            Layout.alignment: Qt.AlignHCenter
            Layout.topMargin: 40
            visible: page.nothing && !artifacts.loading && artifacts.error.length > 0
            Label {
                Layout.alignment: Qt.AlignHCenter
                text: qsTr("Couldn’t Load Artifacts")
                font.bold: true
            }
            Label {
                Layout.alignment: Qt.AlignHCenter
                text: artifacts.error
                color: theme.colors.muted
            }
            Button {
                objectName: "artifactsTryAgain"
                Layout.alignment: Qt.AlignHCenter
                font.capitalization: Font.MixedCase
                text: qsTr("Try Again")
                onClicked: artifacts.refresh()
            }
        }
        ColumnLayout {
            objectName: "artifactsEmpty"
            Layout.alignment: Qt.AlignHCenter
            Layout.topMargin: 40
            Layout.leftMargin: 24
            Layout.rightMargin: 24
            spacing: 6
            visible: page.nothing && !artifacts.loading && artifacts.loaded && artifacts.error.length === 0
            Label {
                Layout.alignment: Qt.AlignHCenter
                text: "🗂"
                font.pixelSize: 34
                color: theme.colors.muted
            }
            Label {
                objectName: "artifactsEmptyTitle"
                Layout.alignment: Qt.AlignHCenter
                font.bold: true
                text: artifacts.empty[0] || ""
            }
            Label {
                Layout.alignment: Qt.AlignHCenter
                Layout.maximumWidth: 460
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                color: theme.colors.muted
                text: artifacts.empty[1] || ""
            }
        }

        // The pictures, then the files and links by day.
        ListView {
            id: list
            objectName: "artifactsList"
            Layout.fillWidth: true
            Layout.fillHeight: true
            visible: !page.nothing
            clip: true
            model: artifacts.rows
            ScrollBar.vertical: ScrollBar {}
            header: Column {
                width: list.width
                spacing: 2
                visible: artifacts.images.count > 0
                Label {
                    visible: artifacts.filter === "all"
                    leftPadding: 16
                    topPadding: 4
                    bottomPadding: 6
                    text: qsTr("Images")
                    color: theme.colors.muted
                    font.pixelSize: 12
                }
                Grid {
                    id: grid
                    objectName: "artifactsGrid"
                    columns: 3
                    spacing: 2
                    readonly property real side: Math.floor((list.width - 4) / 3)
                    Repeater {
                        model: artifacts.images
                        delegate: AbstractButton {
                            id: tile
                            required property string key
                            required property string label
                            required property string source
                            required property string failed
                            objectName: "artifactsTile-" + key
                            width: grid.side
                            height: grid.side
                            Accessible.name: label
                            ToolTip.visible: hovered
                            ToolTip.text: tile.failed.length > 0 ? tile.label + "\n" + tile.failed : tile.label
                            Component.onCompleted: artifacts.preview(key)
                            onClicked: page.openItem(key, "image", failed)
                            TapHandler {
                                acceptedButtons: Qt.RightButton
                                onTapped: (point) => itemMenu.show(tile, tile.key, point.position.x, point.position.y)
                            }
                            background: Rectangle { color: theme.colors.selection }
                            contentItem: Item {
                                Image {
                                    anchors.fill: parent
                                    source: tile.source
                                    visible: tile.source.length > 0
                                    fillMode: Image.PreserveAspectCrop
                                    sourceSize: Qt.size(tile.width * 2, tile.height * 2)
                                    asynchronous: true
                                }
                                Label {
                                    anchors.centerIn: parent
                                    visible: tile.source.length === 0 && tile.failed.length > 0
                                    text: "🖼"
                                    font.pixelSize: 28
                                    color: theme.colors.muted
                                }
                            }
                        }
                    }
                }
                Button {
                    objectName: "artifactsShowAllImages"
                    visible: artifacts.imagesCut
                    flat: true
                    font.capitalization: Font.MixedCase
                    text: qsTr("Show All %n Images", "", artifacts.imageCount) + "  ›"
                    onClicked: artifacts.pickFilter("images")
                }
                Item { width: 1; height: 8 }
            }
            // Files and pictures the gateway can't find, folded at the end.
            footer: Button {
                objectName: "artifactsUnavailable"
                visible: artifacts.unavailableCount > 0
                height: visible ? implicitHeight : 0
                flat: true
                font.capitalization: Font.MixedCase
                text: artifacts.unavailableOpen ? qsTr("Hide Unavailable")
                                                : qsTr("Unavailable (%1)").arg(artifacts.unavailableCount) + "  ›"
                onClicked: artifacts.unavailableOpen = !artifacts.unavailableOpen
            }
            delegate: Column {
                id: entry
                required property int index
                required property string key
                required property string kind
                required property string label
                required property string subtitle
                required property string glyph
                required property string heading
                required property bool first
                width: list.width
                Label {
                    visible: entry.first
                    height: visible ? implicitHeight + 16 : 0
                    leftPadding: 16
                    topPadding: 12
                    text: entry.heading
                    color: theme.colors.muted
                    font.pixelSize: 12
                    font.bold: true
                }
                ItemDelegate {
                    id: rowItem
                    objectName: "artifactsRow-" + entry.index
                    width: list.width
                    height: 60
                    Accessible.name: entry.label + ", " + entry.subtitle
                    onClicked: artifacts.open(entry.key)
                    TapHandler {
                        acceptedButtons: Qt.RightButton
                        onTapped: (point) => itemMenu.show(rowItem, entry.key, point.position.x, point.position.y)
                    }
                    contentItem: RowLayout {
                        spacing: 12
                        Rectangle {
                            Layout.preferredWidth: 40
                            Layout.preferredHeight: 40
                            radius: 8
                            color: theme.colors.selection
                            Label {
                                anchors.centerIn: parent
                                visible: artifacts.opening !== entry.key
                                text: entry.glyph
                                font.pixelSize: 18
                            }
                            BusyIndicator {
                                anchors.centerIn: parent
                                width: 26
                                height: 26
                                visible: artifacts.opening === entry.key
                                running: visible
                            }
                        }
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 2
                            Label {
                                Layout.fillWidth: true
                                text: entry.label
                                elide: Text.ElideMiddle
                            }
                            Label {
                                Layout.fillWidth: true
                                text: entry.subtitle
                                elide: Text.ElideRight
                                color: theme.colors.muted
                                font.pixelSize: 12
                            }
                        }
                        ToolButton {
                            objectName: "artifactsMore-" + entry.index
                            text: "⋯"
                            focusPolicy: Qt.NoFocus
                            Accessible.name: qsTr("More")
                            onClicked: itemMenu.show(this, entry.key, 0, height)
                        }
                    }
                }
            }
        }
    }
}
