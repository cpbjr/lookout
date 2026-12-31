// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// ⋯ › Prompts (HQ's PromptsSheet): the prompts kept on this computer for every bot and chat. A press puts one in the
// message box; each has Edit, Copy and Delete, and a delete can be undone for a few seconds. Save Current Message
// keeps what the message box holds.
Popup {
    id: sheet
    objectName: "promptsSheet"
    modal: true
    focus: true
    padding: 16
    width: Math.min(parent.width - 48, 560)
    height: Math.min(parent.height - 48, 640)
    anchors.centerIn: parent
    background: Rectangle {
        color: theme.background
        border.color: theme.colors.selection
        radius: theme.radius
    }

    // What the message box holds now, and how to put a prompt in it.
    property string draft: ""
    signal insert(string text)
    property string undoWords: ""

    function edit(id) {
        editor.promptId = id
        editor.titleText = id.length > 0 ? backend.promptLibrary.titleOfRaw(id) : ""
        editor.bodyText = id.length > 0 ? backend.promptLibrary.textOf(id) : ""
        editor.open()
    }
    function use(id) {
        sheet.insert(backend.promptLibrary.textOf(id))
        sheet.close()
    }
    function remove(id) {
        undoWords = qsTr("Deleted “%1”").arg(backend.promptLibrary.titleOf(id))
        backend.promptLibrary.remove(id)
        undoTimer.restart()
    }

    Timer {
        id: undoTimer
        interval: 8000
        onTriggered: sheet.undoWords = ""
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 8

        RowLayout {
            Layout.fillWidth: true
            Label {
                Layout.fillWidth: true
                text: qsTr("Prompts")
                font.bold: true
                font.pixelSize: 18
            }
            Button {
                objectName: "promptsNew"
                flat: true
                font.capitalization: Font.MixedCase
                text: qsTr("New Prompt…")
                onClicked: sheet.edit("")
            }
            Button {
                objectName: "promptsDone"
                flat: true
                font.capitalization: Font.MixedCase
                text: qsTr("Done")
                onClicked: sheet.close()
            }
        }
        Button {
            objectName: "promptsSaveDraft"
            Layout.fillWidth: true
            visible: sheet.draft.trim().length > 0 && backend.promptLibrary.count >= 0 && !backend.promptLibrary.contains(sheet.draft)
            flat: true
            font.capitalization: Font.MixedCase
            text: qsTr("Save Current Message")
            onClicked: backend.promptLibrary.add("", sheet.draft)
        }
        Label {
            objectName: "promptsEmpty"
            Layout.fillWidth: true
            Layout.fillHeight: true
            visible: list.count === 0
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
            wrapMode: Text.Wrap
            color: theme.colors.muted
            text: qsTr("No Prompts Yet") + "\n\n"
                  + qsTr("Save words you send often, then put them in the message box in any chat. Your own message’s menu has Save as Prompt.")
        }
        ListView {
            id: list
            objectName: "promptsList"
            Layout.fillWidth: true
            Layout.fillHeight: true
            visible: count > 0
            clip: true
            model: backend.promptLibrary
            ScrollBar.vertical: ScrollBar {}
            delegate: ItemDelegate {
                id: row
                required property int index
                required property string promptId
                required property string displayTitle
                required property string preview
                objectName: "prompt-" + index
                width: ListView.view.width
                onClicked: sheet.use(promptId)
                TapHandler {
                    acceptedButtons: Qt.RightButton
                    onTapped: (point) => { rowMenu.promptId = row.promptId; rowMenu.index = row.index; rowMenu.popup(row, point.position.x, point.position.y) }
                }
                contentItem: ColumnLayout {
                    spacing: 2
                    Label {
                        Layout.fillWidth: true
                        text: row.displayTitle
                        font.bold: true
                        elide: Text.ElideRight
                    }
                    Label {
                        Layout.fillWidth: true
                        visible: row.preview.length > 0
                        text: row.preview
                        color: theme.colors.muted
                        elide: Text.ElideRight
                    }
                }
            }
        }
        RowLayout {
            Layout.fillWidth: true
            visible: sheet.undoWords.length > 0
            Label {
                objectName: "promptsUndoWords"
                Layout.fillWidth: true
                text: sheet.undoWords
                elide: Text.ElideRight
            }
            Button {
                objectName: "promptsUndo"
                flat: true
                font.capitalization: Font.MixedCase
                text: qsTr("Undo")
                onClicked: {
                    backend.promptLibrary.undoRemove()
                    sheet.undoWords = ""
                }
            }
        }
    }

    Menu {
        id: rowMenu
        objectName: "promptMenu"
        property string promptId: ""
        property int index: -1
        MenuItem {
            objectName: "promptUse"
            text: qsTr("Put in Message Box")
            onTriggered: sheet.use(rowMenu.promptId)
        }
        MenuItem {
            objectName: "promptEdit"
            text: qsTr("Edit…")
            onTriggered: sheet.edit(rowMenu.promptId)
        }
        MenuItem {
            objectName: "promptCopy"
            text: qsTr("Copy")
            onTriggered: backend.copyText(backend.promptLibrary.textOf(rowMenu.promptId))
        }
        MenuItem {
            objectName: "promptMoveUp"
            text: qsTr("Move Up")
            enabled: rowMenu.index > 0
            onTriggered: backend.promptLibrary.move(rowMenu.index, rowMenu.index - 1)
        }
        MenuItem {
            objectName: "promptMoveDown"
            text: qsTr("Move Down")
            enabled: rowMenu.index >= 0 && rowMenu.index < list.count - 1
            onTriggered: backend.promptLibrary.move(rowMenu.index, rowMenu.index + 1)
        }
        MenuSeparator {}
        MenuItem {
            objectName: "promptDelete"
            text: qsTr("Delete")
            onTriggered: sheet.remove(rowMenu.promptId)
        }
    }

    // New Prompt and Edit Prompt: an optional title and the words; Save keeps them, blank words delete it.
    Dialog {
        id: editor
        objectName: "promptEditor"
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        width: Math.min(sheet.width, 520)
        property string promptId: ""
        property alias titleText: titleField.text
        property alias bodyText: bodyField.text
        title: promptId.length > 0 ? qsTr("Edit Prompt") : qsTr("New Prompt")
        standardButtons: Dialog.Save | Dialog.Cancel
        onOpened: bodyField.forceActiveFocus()
        onAccepted: {
            if (promptId.length > 0)
                backend.promptLibrary.update(promptId, titleField.text, bodyField.text)
            else
                backend.promptLibrary.add(titleField.text, bodyField.text)
        }
        ColumnLayout {
            anchors.fill: parent
            spacing: 8
            TextField {
                id: titleField
                objectName: "promptTitleField"
                Layout.fillWidth: true
                placeholderText: qsTr("Title (optional)")
            }
            ScrollView {
                Layout.fillWidth: true
                Layout.preferredHeight: 180
                TextArea {
                    id: bodyField
                    objectName: "promptTextField"
                    wrapMode: TextEdit.Wrap
                    placeholderText: qsTr("Write the prompt…")
                }
            }
        }
    }
}
