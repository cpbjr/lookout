// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Tiles (HQ's pinned artifacts): the files, pictures and links you pinned from Artifacts, on pages of tiles. A page
// draws as a picture of itself, read again as often as it asks; a press opens it, and its menu renames, resizes,
// moves or unpins it.
Item {
    id: page
    objectName: "tilesView"
    readonly property var tiles: backend.tiles
    readonly property int columns: Math.max(1, Math.min(4, Math.floor(width / 200)))
    readonly property int gap: 10
    readonly property real cell: (width - gap * (columns - 1)) / columns

    Menu {
        id: tileMenu
        objectName: "tilesMenu"
        property var tile: ({})
        function show(from, tile, x, y) {
            tileMenu.tile = tile
            popup(from, x, y)
        }
        MenuItem { text: qsTr("Open"); onTriggered: page.tiles.open(tileMenu.tile.id) }
        MenuItem { objectName: "tilesShowInChat"; text: qsTr("Show in Chat"); onTriggered: page.tiles.showInChat(tileMenu.tile.id) }
        MenuItem {
            objectName: "tilesRename"
            text: qsTr("Rename…")
            onTriggered: renameDialog.ask(tileMenu.tile.id, tileMenu.tile.name)
        }
        Menu {
            id: sizeMenu
            objectName: "tilesSize"
            title: qsTr("Size")
            Instantiator {
                model: page.tiles.sizeChoices
                delegate: MenuItem {
                    objectName: "tilesSize-" + modelData.value
                    text: modelData.label
                    checkable: true
                    checked: tileMenu.tile.size === modelData.value
                    onTriggered: page.tiles.setSize(tileMenu.tile.id, modelData.value)
                }
                onObjectAdded: (index, object) => sizeMenu.insertItem(index, object)
                onObjectRemoved: (index, object) => sizeMenu.removeItem(object)
            }
        }
        Menu {
            id: moveMenu
            objectName: "tilesMoveTo"
            title: qsTr("Move to Page")
            Instantiator {
                model: page.tiles.pages
                delegate: MenuItem {
                    text: modelData.name
                    enabled: modelData.id !== page.tiles.page
                    onTriggered: page.tiles.moveToPage(tileMenu.tile.id, modelData.id)
                }
                onObjectAdded: (index, object) => moveMenu.insertItem(index, object)
                onObjectRemoved: (index, object) => moveMenu.removeItem(object)
            }
        }
        MenuItem { text: qsTr("Move Earlier"); onTriggered: page.tiles.move(tileMenu.tile.id, -1) }
        MenuItem { text: qsTr("Move Later"); onTriggered: page.tiles.move(tileMenu.tile.id, 1) }
        MenuItem {
            text: qsTr("Draw Again")
            visible: !!tileMenu.tile.page
            height: visible ? implicitHeight : 0
            onTriggered: page.tiles.redraw(tileMenu.tile.id)
        }
        MenuSeparator {}
        MenuItem { objectName: "tilesUnpin"; text: qsTr("Unpin"); onTriggered: page.tiles.unpin(tileMenu.tile.id) }
    }

    Dialog {
        id: renameDialog
        objectName: "tilesRenameDialog"
        property string tileId: ""
        property bool forPage: false
        function ask(id, name, isPage) {
            tileId = id
            forPage = !!isPage
            nameField.text = name
            open()
            nameField.selectAll()
            nameField.forceActiveFocus()
        }
        title: forPage ? qsTr("Rename Page") : qsTr("Rename Tile")
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        width: Math.min(page.width, 400)
        background: Rectangle { color: theme.background; border.color: theme.colors.selection; radius: theme.radius }
        TextField {
            id: nameField
            objectName: "tilesNameField"
            width: parent.width
            selectByMouse: true
            onAccepted: renameDialog.accept()
        }
        footer: DialogButtonBox {
            Button { text: qsTr("Cancel"); flat: true; font.capitalization: Font.MixedCase; DialogButtonBox.buttonRole: DialogButtonBox.RejectRole }
            Button {
                objectName: "tilesNameSave"
                text: renameDialog.tileId.length > 0 ? qsTr("Rename") : qsTr("Add Page")
                font.capitalization: Font.MixedCase
                enabled: nameField.text.trim().length > 0
                DialogButtonBox.buttonRole: DialogButtonBox.AcceptRole
            }
        }
        onAccepted: {
            if (forPage && tileId.length === 0)
                page.tiles.addPage(nameField.text)
            else if (forPage)
                page.tiles.renamePage(tileId, nameField.text)
            else
                page.tiles.rename(tileId, nameField.text)
        }
    }

    Dialog {
        id: deletePageDialog
        objectName: "tilesDeletePageDialog"
        property var target: ({})
        title: qsTr("Delete “%1”?").arg(target.name || "")
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        width: Math.min(page.width, 400)
        background: Rectangle { color: theme.background; border.color: theme.colors.selection; radius: theme.radius }
        Label {
            width: parent.width
            wrapMode: Text.Wrap
            text: qsTr("The page goes. Its tiles move to Main.")
        }
        footer: DialogButtonBox {
            Button { text: qsTr("Cancel"); flat: true; font.capitalization: Font.MixedCase; DialogButtonBox.buttonRole: DialogButtonBox.RejectRole }
            Button {
                objectName: "tilesDeletePageYes"
                text: qsTr("Delete Page")
                font.capitalization: Font.MixedCase
                palette.buttonText: theme.colors.red
                DialogButtonBox.buttonRole: DialogButtonBox.AcceptRole
            }
        }
        onAccepted: page.tiles.deletePage(target.id)
    }

    Menu {
        id: pageMenu
        objectName: "tilesPageMenu"
        property var target: ({})
        MenuItem {
            objectName: "tilesRenamePage"
            text: qsTr("Rename Page…")
            onTriggered: renameDialog.ask(pageMenu.target.id, pageMenu.target.name, true)
        }
        MenuItem {
            objectName: "tilesDeletePage"
            text: qsTr("Delete Page…")
            enabled: !pageMenu.target.main
            onTriggered: {
                deletePageDialog.target = pageMenu.target
                deletePageDialog.open()
            }
        }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 8

        // The pages.
        RowLayout {
            Layout.fillWidth: true
            Row {
            spacing: 4
            Repeater {
                model: page.tiles.pages
                delegate: Button {
                    required property var modelData
                    objectName: "tilesPage-" + modelData.id
                    flat: page.tiles.page !== modelData.id
                    highlighted: page.tiles.page === modelData.id
                    font.capitalization: Font.MixedCase
                    text: modelData.name + (modelData.count > 0 ? "  " + modelData.count : "")
                    onClicked: page.tiles.page = modelData.id
                    TapHandler {
                        acceptedButtons: Qt.RightButton
                        onTapped: {
                            pageMenu.target = parent.modelData
                            pageMenu.popup()
                        }
                    }
                }
            }
            }
            Button {
                objectName: "tilesNewPage"
                flat: true
                font.capitalization: Font.MixedCase
                text: "+  " + qsTr("New Page")
                onClicked: renameDialog.ask("", "", true)
            }
            Item { Layout.fillWidth: true }
        }

        ColumnLayout {
            objectName: "tilesEmpty"
            visible: page.tiles.tiles.length === 0
            Layout.fillWidth: true
            Layout.topMargin: 40
            spacing: 6
            Label {
                Layout.alignment: Qt.AlignHCenter
                text: page.tiles.count === 0 ? qsTr("No Tiles Yet") : qsTr("Nothing on This Page")
                font.bold: true
                font.pixelSize: 16
            }
            Label {
                Layout.fillWidth: true
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                color: theme.colors.muted
                text: qsTr("Pin a page, picture, file or link from Artifacts, and it shows here as a tile. A page your bot keeps up to date stays current.")
            }
        }

        ScrollView {
            objectName: "tilesGrid"
            visible: page.tiles.tiles.length > 0
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            contentWidth: availableWidth
            Flow {
                width: parent.width
                spacing: page.gap
                Repeater {
                    model: page.tiles.tiles
                    delegate: Rectangle {
                        id: tile
                        required property var modelData
                        required property int index
                        objectName: "tile-" + index
                        width: Math.min(page.columns, modelData.columns) * page.cell + (Math.min(page.columns, modelData.columns) - 1) * page.gap
                        height: modelData.rows * page.cell * 0.75 + (modelData.rows - 1) * page.gap
                        radius: theme.radius
                        color: theme.colors.selection
                        clip: true
                        Accessible.role: Accessible.Button
                        Accessible.name: modelData.name + ", " + modelData.bot
                        Image {
                            objectName: "tilePicture-" + tile.index
                            anchors.fill: parent
                            anchors.bottomMargin: tileName.height + 8
                            visible: tile.modelData.picture.length > 0
                            source: tile.modelData.picture
                            fillMode: tile.modelData.kind === "image" ? Image.PreserveAspectCrop : Image.PreserveAspectFit
                            asynchronous: true
                            cache: false
                        }
                        Label {
                            anchors.centerIn: parent
                            anchors.verticalCenterOffset: -tileName.height / 2
                            visible: tile.modelData.picture.length === 0
                            text: tile.modelData.kind === "link" ? "🔗" : tile.modelData.kind === "image" ? "🖼" : tile.modelData.page ? "▤" : "📄"
                            font.pixelSize: 28
                            color: theme.colors.muted
                        }
                        Label {
                            objectName: "tileLive-" + tile.index
                            visible: tile.modelData.live
                            anchors.top: parent.top
                            anchors.right: parent.right
                            anchors.margins: 6
                            text: "↻"
                            color: theme.colors.green
                            Accessible.name: qsTr("Kept up to date")
                        }
                        ColumnLayout {
                            id: tileName
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.bottom: parent.bottom
                            anchors.margins: 8
                            spacing: 0
                            Label {
                                objectName: "tileName-" + tile.index
                                Layout.fillWidth: true
                                text: tile.modelData.name
                                elide: Text.ElideRight
                                font.bold: true
                            }
                            Label {
                                Layout.fillWidth: true
                                text: tile.modelData.bot
                                elide: Text.ElideRight
                                font.pixelSize: 11
                                color: theme.colors.muted
                            }
                        }
                        MouseArea {
                            anchors.fill: parent
                            acceptedButtons: Qt.LeftButton | Qt.RightButton
                            cursorShape: Qt.PointingHandCursor
                            onClicked: (mouse) => {
                                if (mouse.button === Qt.RightButton)
                                    tileMenu.show(tile, tile.modelData, mouse.x, mouse.y)
                                else
                                    page.tiles.open(tile.modelData.id)
                            }
                        }
                        ToolButton {
                            objectName: "tileMore-" + tile.index
                            anchors.top: parent.top
                            anchors.left: parent.left
                            text: "⋯"
                            Accessible.name: qsTr("More for %1").arg(tile.modelData.name)
                            onClicked: tileMenu.show(this, tile.modelData, 0, height)
                        }
                    }
                }
            }
        }
    }
}
