// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Bot Profiles, under Settings (HQ's spec 3x-morepages §10): every profile with its model and skills; a profile's facts,
// Instructions (its SOUL.md) read and edited, Rename Bot and Delete Bot for any but the default.
Item {
    id: page
    objectName: "profilesView"
    readonly property var profiles: backend.profiles
    readonly property var open: profiles.open
    readonly property bool hasOpen: open.name !== undefined
    readonly property bool canChange: hasOpen && !open.isDefault && profiles.online && !profiles.renaming && !profiles.deleting
    // Instructions: read-only until Edit.
    property bool editing: false
    readonly property bool dirty: editing && soulEdit.text !== profiles.soulText

    function cancelEditing() {
        if (dirty)
            discardDialog.open()
        else
            endEditing()
    }
    function endEditing() {
        editing = false
        soulEdit.text = profiles.soulText
        profiles.endEditing()
    }

    Connections {
        target: page.profiles
        function onSoulChanged() {
            if (!page.editing)
                soulEdit.text = page.profiles.soulText
        }
        function onSoulSaved() {
            page.editing = false
            soulEdit.text = page.profiles.soulText
        }
    }

    component Fact: RowLayout {
        property string label
        property string value
        property string name
        visible: value.length > 0
        Layout.fillWidth: true
        Layout.leftMargin: 16
        Layout.rightMargin: 16
        Label { text: label; color: theme.colors.muted; Layout.preferredWidth: 140 }
        Label { objectName: name; text: value; Layout.fillWidth: true; elide: Text.ElideMiddle }
    }

    // Rename Bot: the name rule checked as it's typed.
    Dialog {
        id: renameDialog
        objectName: "profileRename"
        readonly property string verdict: page.profiles.renameCheck(renameField.text)
        function ask() {
            renameField.text = page.open.name
            open()
        }
        onOpened: {
            renameField.forceActiveFocus()
            renameField.selectAll()
        }
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: 400
        modal: true
        title: qsTr("Rename Bot")
        background: Rectangle { color: theme.background; border.color: theme.colors.selection; radius: theme.radius }
        contentItem: ColumnLayout {
            spacing: 8
            TextField {
                id: renameField
                objectName: "profileRenameField"
                Layout.fillWidth: true
                selectByMouse: true
                maximumLength: 64
                color: renameDialog.verdict === "invalid" && text.length > 0 ? theme.colors.red : theme.foreground
                onAccepted: if (renameGo.enabled) renameGo.clicked()
            }
            Label {
                objectName: "profileRenameHint"
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: renameDialog.verdict === "invalid" && renameField.text.length > 0 ? theme.colors.red : theme.colors.muted
                text: qsTr("Lowercase letters, digits, hyphens, and underscores. Must start with a letter or digit.")
            }
            RowLayout {
                Layout.alignment: Qt.AlignRight
                Button { flat: true; font.capitalization: Font.MixedCase; text: qsTr("Cancel"); onClicked: renameDialog.close() }
                Button {
                    id: renameGo
                    objectName: "profileRenameGo"
                    font.capitalization: Font.MixedCase
                    text: qsTr("Rename")
                    enabled: renameDialog.verdict === "ok" || renameDialog.verdict === "taken"
                    onClicked: {
                        renameDialog.close()
                        page.profiles.rename(page.open.name, renameField.text)
                    }
                }
            }
        }
    }

    // Delete Bot asks first: it can't be undone.
    Dialog {
        id: deleteDialog
        objectName: "profileDelete"
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: 420
        modal: true
        title: page.hasOpen ? qsTr("Delete “%1”?").arg(page.open.title) : ""
        background: Rectangle { color: theme.background; border.color: theme.colors.selection; radius: theme.radius }
        contentItem: ColumnLayout {
            spacing: 12
            Label {
                objectName: "profileDeleteMessage"
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: page.hasOpen ? page.profiles.deleteMessage(page.open.name) : ""
            }
            RowLayout {
                Layout.alignment: Qt.AlignRight
                Button { flat: true; font.capitalization: Font.MixedCase; text: qsTr("Cancel"); onClicked: deleteDialog.close() }
                Button {
                    objectName: "profileDeleteYes"
                    font.capitalization: Font.MixedCase
                    text: qsTr("Delete Bot")
                    palette.buttonText: theme.colors.red
                    onClicked: {
                        deleteDialog.close()
                        page.profiles.remove(page.open.name)
                    }
                }
            }
        }
    }

    Dialog {
        id: discardDialog
        objectName: "soulDiscard"
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: 400
        modal: true
        title: qsTr("Discard Changes?")
        background: Rectangle { color: theme.background; border.color: theme.colors.selection; radius: theme.radius }
        contentItem: ColumnLayout {
            spacing: 12
            Label { Layout.fillWidth: true; wrapMode: Text.Wrap; text: qsTr("Your Instructions edits have not been saved.") }
            RowLayout {
                Layout.alignment: Qt.AlignRight
                Button {
                    objectName: "soulKeepEditing"
                    flat: true
                    font.capitalization: Font.MixedCase
                    text: qsTr("Keep Editing")
                    onClicked: discardDialog.close()
                }
                Button {
                    objectName: "soulDiscardYes"
                    font.capitalization: Font.MixedCase
                    text: qsTr("Discard Changes")
                    palette.buttonText: theme.colors.red
                    onClicked: {
                        discardDialog.close()
                        page.endEditing()
                    }
                }
            }
        }
    }

    // A draft kept from last time, offered back when the gateway's text differs.
    Dialog {
        id: restoreDialog
        objectName: "soulRestore"
        visible: page.profiles.draftOffered
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: 420
        modal: true
        closePolicy: Popup.NoAutoClose
        title: qsTr("Restore Unsaved Changes?")
        background: Rectangle { color: theme.background; border.color: theme.colors.selection; radius: theme.radius }
        contentItem: ColumnLayout {
            spacing: 12
            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: page.hasOpen ? qsTr("You were editing %1’s Instructions and your changes were not saved.").arg(page.open.title) : ""
            }
            RowLayout {
                Layout.alignment: Qt.AlignRight
                Button {
                    objectName: "soulRestoreDiscard"
                    flat: true
                    font.capitalization: Font.MixedCase
                    text: qsTr("Discard")
                    onClicked: page.profiles.discardDraft()
                }
                Button {
                    objectName: "soulRestoreYes"
                    font.capitalization: Font.MixedCase
                    text: qsTr("Restore")
                    onClicked: {
                        const draft = page.profiles.restoreDraft()
                        page.editing = true
                        soulEdit.text = draft
                        soulEdit.forceActiveFocus()
                    }
                }
            }
        }
    }

    // Save found the file changed on the gateway since it was opened.
    Dialog {
        id: conflictDialog
        objectName: "soulConflict"
        visible: page.profiles.conflict
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: 420
        modal: true
        closePolicy: Popup.NoAutoClose
        title: qsTr("Instructions Changed on Your Gateway")
        background: Rectangle { color: theme.background; border.color: theme.colors.selection; radius: theme.radius }
        contentItem: ColumnLayout {
            spacing: 12
            Label { Layout.fillWidth: true; wrapMode: Text.Wrap; text: qsTr("Someone else changed this file since you opened it.") }
            RowLayout {
                Layout.alignment: Qt.AlignRight
                Button { flat: true; font.capitalization: Font.MixedCase; text: qsTr("Cancel"); onClicked: page.profiles.cancelConflict() }
                Button {
                    objectName: "soulUseTheirs"
                    flat: true
                    font.capitalization: Font.MixedCase
                    text: qsTr("Use Their Version")
                    onClicked: page.profiles.useTheirs()
                }
                Button {
                    objectName: "soulReplace"
                    font.capitalization: Font.MixedCase
                    text: qsTr("Replace It")
                    palette.buttonText: theme.colors.red
                    onClicked: page.profiles.replaceTheirs()
                }
            }
        }
    }

    // A bot's own Default Model, chosen from that bot's catalog.
    Dialog {
        id: modelDialog
        objectName: "profileModelDialog"
        visible: page.profiles.modelState !== ""
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(page.width - 48, 520)
        modal: true
        closePolicy: page.profiles.switching ? Popup.NoAutoClose : Popup.CloseOnEscape
        title: qsTr("Default Model")
        background: Rectangle { color: theme.background; border.color: theme.colors.selection; radius: theme.radius }
        onClosed: if (page.profiles.modelState !== "") page.profiles.closeModelChooser()
        contentItem: ColumnLayout {
            spacing: 8
            Label {
                objectName: "profileModelScope"
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: theme.colors.muted
                text: page.profiles.modelScope
            }
            Label {
                objectName: "profileModelLoading"
                visible: page.profiles.modelState === "loading"
                text: qsTr("Loading models…")
                color: theme.colors.muted
            }
            Label {
                objectName: "profileModelSwitching"
                visible: page.profiles.switching
                text: qsTr("Switching…")
                color: theme.colors.muted
            }
            Label {
                objectName: "profileModelError"
                visible: page.profiles.modelState === "failed"
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: theme.colors.red
                text: qsTr("Couldn’t Load Models") + (page.profiles.modelError.length > 0 ? "\n" + page.profiles.modelError : "")
            }
            Button {
                objectName: "profileModelRetry"
                visible: page.profiles.modelState === "failed"
                flat: true
                font.capitalization: Font.MixedCase
                text: qsTr("Try Again")
                onClicked: page.profiles.openModelChooser()
            }
            ListView {
                id: modelList
                objectName: "profileModelList"
                visible: page.profiles.modelState === "shown"
                Layout.fillWidth: true
                Layout.preferredHeight: Math.min(300, Math.max(48, page.profiles.modelChoices.length * 44))
                clip: true
                model: page.profiles.modelChoices
                delegate: ItemDelegate {
                    id: modelRow
                    required property var modelData
                    required property int index
                    objectName: "profileModelChoice-" + index
                    width: ListView.view.width
                    enabled: !page.profiles.switching
                    text: modelData.providerName + " · " + modelData.name
                    onClicked: page.profiles.chooseModel(modelData.provider, modelData.model)
                }
            }
            Label {
                objectName: "profileModelSaveError"
                visible: page.profiles.modelSaveError.length > 0
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: theme.colors.red
                text: visible ? qsTr("Couldn’t Change the Model") + "\n" + page.profiles.modelSaveError : ""
            }
            Button {
                objectName: "profileModelSaveRetry"
                visible: page.profiles.modelSaveError.length > 0
                flat: true
                font.capitalization: Font.MixedCase
                text: qsTr("Try Again")
                onClicked: page.profiles.retryModel()
            }
            RowLayout {
                Layout.alignment: Qt.AlignRight
                Button {
                    objectName: "profileModelClose"
                    flat: true
                    font.capitalization: Font.MixedCase
                    text: qsTr("Cancel")
                    enabled: !page.profiles.switching
                    onClicked: page.profiles.closeModelChooser()
                }
            }
        }
    }

    // An expensive model asks first.
    Dialog {
        id: modelConfirmDialog
        objectName: "profileModelConfirm"
        visible: page.profiles.modelConfirm.length > 0
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: 420
        modal: true
        closePolicy: Popup.NoAutoClose
        title: page.profiles.modelConfirmTitle
        background: Rectangle { color: theme.background; border.color: theme.colors.selection; radius: theme.radius }
        contentItem: ColumnLayout {
            spacing: 12
            Label {
                objectName: "profileModelConfirmMessage"
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: page.profiles.modelConfirm
            }
            RowLayout {
                Layout.alignment: Qt.AlignRight
                Button {
                    objectName: "profileModelConfirmCancel"
                    flat: true
                    font.capitalization: Font.MixedCase
                    text: qsTr("Cancel")
                    onClicked: page.profiles.cancelModelConfirm()
                }
                Button {
                    objectName: "profileModelUseIt"
                    font.capitalization: Font.MixedCase
                    text: qsTr("Use It")
                    onClicked: page.profiles.confirmModel()
                }
            }
        }
    }

    // ---- The list
    ColumnLayout {
        anchors.fill: parent
        visible: !page.hasOpen
        spacing: 4
        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: 8
            Layout.rightMargin: 16
            Layout.topMargin: 8
            Button {
                objectName: "profilesBack"
                flat: true
                font.capitalization: Font.MixedCase
                text: "‹  " + qsTr("Settings")
                onClicked: backend.settings.back()
            }
            Item { Layout.fillWidth: true }
            TextField {
                objectName: "profilesSearch"
                Layout.preferredWidth: 240
                placeholderText: qsTr("Search Profiles")
                selectByMouse: true
                text: page.profiles.query
                onTextEdited: page.profiles.query = text
            }
        }
        Label {
            objectName: "profilesError"
            visible: page.profiles.error.length > 0
            Layout.leftMargin: 16
            Layout.rightMargin: 16
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            text: qsTr("Couldn’t Load Profiles") + "\n" + page.profiles.error
            color: theme.colors.red
        }
        RowLayout {
            visible: page.profiles.error.length > 0 || page.profiles.stale.length > 0
            Layout.leftMargin: 16
            Label {
                objectName: "profilesStale"
                visible: page.profiles.stale.length > 0
                text: qsTr("Couldn’t refresh. %1").arg(page.profiles.stale)
                color: theme.colors.orange
            }
            Button {
                objectName: "profilesRetry"
                flat: true
                font.capitalization: Font.MixedCase
                text: qsTr("Try Again")
                onClicked: page.profiles.load()
            }
        }
        Label {
            visible: !page.profiles.loaded
            Layout.leftMargin: 16
            text: qsTr("Loading profiles…")
            color: theme.colors.muted
        }
        ListView {
            objectName: "profilesList"
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            model: page.profiles.rows
            delegate: ItemDelegate {
                required property var modelData
                required property int index
                objectName: "profileRow-" + index
                width: ListView.view.width
                topPadding: 12
                bottomPadding: 12
                onClicked: page.profiles.openProfile(modelData.name)
                contentItem: ColumnLayout {
                    spacing: 2
                    Label { text: modelData.title; font.bold: true }
                    Label {
                        objectName: "profileLine"
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        text: modelData.line
                        color: theme.colors.muted
                        font.pixelSize: 12
                    }
                }
            }
            footer: Label {
                objectName: "profilesCount"
                visible: page.profiles.loaded && page.profiles.error.length === 0
                width: ListView.view.width
                horizontalAlignment: Text.AlignHCenter
                topPadding: 12
                bottomPadding: 12
                text: page.profiles.count
                color: theme.colors.muted
                font.pixelSize: 12
            }
        }
    }

    // ---- A profile's page
    ScrollView {
        anchors.fill: parent
        contentWidth: availableWidth
        visible: page.hasOpen && page.profiles.soulState === ""
        ColumnLayout {
            width: parent.width
            spacing: 8
            Button {
                objectName: "profileBack"
                Layout.leftMargin: 8
                Layout.topMargin: 8
                flat: true
                font.capitalization: Font.MixedCase
                text: "‹  " + qsTr("Bot Profiles")
                onClicked: page.profiles.closeProfile()
            }
            Label {
                objectName: "profileTitle"
                Layout.leftMargin: 16
                text: page.hasOpen ? page.open.title : ""
                font.pixelSize: 18
                font.bold: true
            }
            Fact { name: "profileId"; label: qsTr("Bot ID"); value: page.hasOpen ? page.open.name : "" }
            RowLayout {
                visible: page.hasOpen
                Layout.fillWidth: true
                Layout.leftMargin: 16
                Layout.rightMargin: 16
                spacing: 0
                Label { text: qsTr("Default Model"); color: theme.colors.muted; Layout.preferredWidth: 140 }
                Button {
                    objectName: "profileModel"
                    Layout.fillWidth: true
                    flat: true
                    font.capitalization: Font.MixedCase
                    enabled: page.profiles.online
                    text: page.profiles.switching ? qsTr("Switching…")
                        : (page.hasOpen ? page.open.model : "") + (page.profiles.online ? "  ›" : "")
                    onClicked: page.profiles.openModelChooser()
                }
            }
            Fact { name: "profileProvider"; label: qsTr("Provider"); value: page.hasOpen ? page.open.provider : "" }
            Fact { name: "profileSkills"; label: qsTr("Skills Installed"); value: page.hasOpen ? page.open.skills : "" }
            RowLayout {
                visible: page.hasOpen && page.open.path.length > 0
                Layout.fillWidth: true
                Layout.leftMargin: 16
                Layout.rightMargin: 16
                Label { text: qsTr("Folder"); color: theme.colors.muted; Layout.preferredWidth: 140 }
                Label { objectName: "profileFolder"; text: page.hasOpen ? page.open.path : ""; Layout.fillWidth: true; elide: Text.ElideMiddle }
                Button {
                    objectName: "profileCopyFolder"
                    flat: true
                    font.capitalization: Font.MixedCase
                    text: qsTr("Copy")
                    onClicked: page.profiles.copy(page.open.path)
                }
            }
            Button {
                objectName: "profileInstructions"
                Layout.leftMargin: 8
                flat: true
                font.capitalization: Font.MixedCase
                text: qsTr("Instructions") + "  ›"
                enabled: page.profiles.online
                onClicked: {
                    page.editing = false
                    page.profiles.openSoul()
                }
            }
            RowLayout {
                visible: page.hasOpen && !page.open.isDefault
                Layout.leftMargin: 8
                Button {
                    objectName: "profileRenameButton"
                    flat: true
                    font.capitalization: Font.MixedCase
                    text: page.profiles.renaming ? qsTr("Renaming…") : qsTr("Rename Bot…")
                    enabled: page.canChange
                    onClicked: renameDialog.ask()
                }
                Button {
                    objectName: "profileDeleteButton"
                    flat: true
                    font.capitalization: Font.MixedCase
                    text: page.profiles.deleting ? qsTr("Deleting…") : qsTr("Delete Bot…")
                    enabled: page.canChange
                    palette.buttonText: theme.colors.red
                    onClicked: deleteDialog.open()
                }
            }
            Label {
                objectName: "profileDefaultNote"
                visible: page.hasOpen && page.open.isDefault
                Layout.leftMargin: 16
                Layout.rightMargin: 16
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: theme.colors.muted
                font.pixelSize: 12
                text: qsTr("The default profile can’t be renamed or deleted.")
            }
        }
    }

    // ---- Instructions (SOUL.md)
    ColumnLayout {
        anchors.fill: parent
        visible: page.hasOpen && page.profiles.soulState !== ""
        spacing: 6
        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: 8
            Layout.rightMargin: 16
            Layout.topMargin: 8
            // While editing, Cancel takes the place of the way back, so a stray click can't drop the edits.
            Button {
                objectName: "soulBack"
                visible: !page.editing
                flat: true
                font.capitalization: Font.MixedCase
                text: "‹  " + (page.hasOpen ? page.open.title : "")
                onClicked: page.profiles.closeSoul()
            }
            Button {
                objectName: "soulCancel"
                visible: page.editing
                flat: true
                font.capitalization: Font.MixedCase
                text: qsTr("Cancel")
                enabled: !page.profiles.saving
                onClicked: page.cancelEditing()
            }
            Label { text: qsTr("Instructions"); font.bold: true; Layout.fillWidth: true; horizontalAlignment: Text.AlignHCenter }
            Button {
                objectName: "soulEdit"
                visible: !page.editing
                font.capitalization: Font.MixedCase
                text: qsTr("Edit")
                enabled: page.profiles.soulState === "shown" && page.profiles.online
                onClicked: {
                    page.editing = true
                    soulEdit.forceActiveFocus()
                }
            }
            Button {
                objectName: "soulSave"
                visible: page.editing
                font.capitalization: Font.MixedCase
                highlighted: true
                text: page.profiles.saving ? qsTr("Saving…") : qsTr("Save")
                enabled: page.dirty && !page.profiles.saving
                onClicked: page.profiles.save(soulEdit.text)
            }
        }
        Label {
            visible: page.profiles.soulState === "loading"
            Layout.leftMargin: 16
            text: qsTr("Loading Instructions…")
            color: theme.colors.muted
        }
        ColumnLayout {
            visible: page.profiles.soulState === "failed"
            Layout.leftMargin: 16
            Label { text: qsTr("Couldn’t Load Instructions"); font.bold: true }
            Label { objectName: "soulLoadError"; text: page.profiles.soulError; color: theme.colors.muted }
            Button { flat: true; font.capitalization: Font.MixedCase; text: qsTr("Try Again"); onClicked: page.profiles.openSoul() }
        }
        // A refused Save: the reason and Try Again, with nothing typed lost.
        Rectangle {
            objectName: "soulSaveFailed"
            visible: page.profiles.saveError.length > 0
            Layout.fillWidth: true
            Layout.leftMargin: 16
            Layout.rightMargin: 16
            implicitHeight: failColumn.implicitHeight + 16
            radius: theme.radius
            color: theme.colors.selection
            RowLayout {
                id: failColumn
                anchors.fill: parent
                anchors.margins: 8
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 0
                    Label { text: qsTr("Couldn’t Save Instructions"); font.bold: true; color: theme.colors.red }
                    Label { objectName: "soulSaveReason"; Layout.fillWidth: true; wrapMode: Text.Wrap; text: page.profiles.saveError }
                }
                Button {
                    objectName: "soulSaveRetry"
                    flat: true
                    font.capitalization: Font.MixedCase
                    text: qsTr("Try Again")
                    enabled: !page.profiles.saving
                    onClicked: page.profiles.save(soulEdit.text)
                }
            }
        }
        ScrollView {
            visible: page.profiles.soulState === "shown"
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.leftMargin: 16
            Layout.rightMargin: 16
            Layout.bottomMargin: 16
            TextArea {
                id: soulEdit
                objectName: "soulText"
                readOnly: !page.editing
                wrapMode: TextEdit.Wrap
                selectByMouse: true
                font.family: "monospace"
                placeholderText: qsTr("This bot has no instructions yet. What you write here tells the bot who it is.")
                onTextChanged: if (page.editing) page.profiles.typed(text)
                Keys.onEscapePressed: if (page.editing) page.cancelEditing()
            }
        }
    }
}
