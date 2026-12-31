// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Files and Review, under Settings (HQ's spec 3x-morepages §11): a bot's folder on the gateway's computer, to browse
// and read, and what changed in it since the last commit. Nothing here writes.
Item {
    id: page
    objectName: "workspaceView"
    readonly property var ws: backend.workspace
    readonly property bool reviewing: ws.mode === "review"
    readonly property bool reading: ws.file.path !== undefined
    readonly property string rootWord: reviewing ? (backend.settings.fromChat ? qsTr("Changes") : qsTr("Review")) : qsTr("Files")

    // Choose Folder…: folders only, from the root's parent.
    Dialog {
        id: picker
        objectName: "workspacePicker"
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(560, parent.width - 48)
        height: Math.min(520, parent.height - 48)
        modal: true
        title: qsTr("Choose Folder")
        onClosed: page.ws.cancelPick()
        background: Rectangle { color: theme.background; border.color: theme.colors.selection; radius: theme.radius }
        Connections {
            target: page.ws
            function onPickChanged() {
                if (page.ws.picking && !picker.visible)
                    picker.open()
                else if (!page.ws.picking && picker.visible)
                    picker.close()
            }
        }
        contentItem: ColumnLayout {
            spacing: 6
            RowLayout {
                Layout.fillWidth: true
                Button {
                    objectName: "workspacePickUp"
                    flat: true
                    text: "↑"
                    enabled: page.ws.pickDir !== "/"
                    onClicked: page.ws.pickUp()
                }
                Label {
                    objectName: "workspacePickDir"
                    Layout.fillWidth: true
                    elide: Text.ElideMiddle
                    font: win.monoFont
                    text: page.ws.pickShown
                }
            }
            Label {
                visible: page.ws.pickError.length > 0
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: theme.colors.red
                text: page.ws.pickError
            }
            ScrollView {
                id: pickScroll
                Layout.fillWidth: true
                Layout.fillHeight: true
                contentWidth: availableWidth
                clip: true
                ColumnLayout {
                    width: pickScroll.availableWidth
                    spacing: 0
                    Repeater {
                        model: page.ws.pickFolders
                        delegate: ItemDelegate {
                            required property var modelData
                            required property int index
                            objectName: "workspacePickFolder-" + index
                            Layout.fillWidth: true
                            text: "📁  " + modelData.name
                            onClicked: page.ws.pickInto(modelData.path)
                        }
                    }
                }
            }
            RowLayout {
                Layout.alignment: Qt.AlignRight
                Button { flat: true; font.capitalization: Font.MixedCase; text: qsTr("Cancel"); onClicked: picker.close() }
                AccentButton {
                    objectName: "workspaceUseThis"
                    text: qsTr("Use This Folder")
                    onClicked: page.ws.useThisFolder()
                }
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
                objectName: "workspaceBack"
                flat: true
                font.capitalization: Font.MixedCase
                text: "‹  " + (page.reading ? page.rootWord : backend.settings.fromChat ? qsTr("Back") : qsTr("Settings"))
                onClicked: page.reading ? page.ws.closeFile()
                           : backend.settings.fromChat ? backend.closeChatWorkspace() : backend.settings.back()
            }
            Item { Layout.fillWidth: true }
            ComboBox {
                objectName: "workspaceBot"
                visible: backend.bots.count > 1 && !page.reading
                model: backend.bots
                textRole: "name"
                valueRole: "profile"
                Component.onCompleted: currentIndex = Math.max(0, indexOfValue(page.ws.profile))
                onActivated: page.ws.open(page.ws.mode, currentValue)
            }
            Button {
                flat: true
                font.capitalization: Font.MixedCase
                visible: !page.reading
                text: qsTr("Refresh")
                enabled: !page.ws.loading && backend.status === "connected"
                onClicked: page.ws.refresh()
            }
        }

        // The root, where it came from, and Choose Folder….
        RowLayout {
            visible: !page.reading && page.ws.root.length > 0
            Layout.fillWidth: true
            Layout.leftMargin: 16
            Layout.rightMargin: 16
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 0
                Label {
                    objectName: "workspaceRoot"
                    Layout.fillWidth: true
                    elide: Text.ElideMiddle
                    font: win.monoFont
                    text: page.ws.rootShown
                }
                Label { objectName: "workspaceRootLine"; color: theme.colors.muted; font.pixelSize: 12; text: page.ws.rootLine }
            }
            Button {
                objectName: "workspaceChoose"
                flat: true
                font.capitalization: Font.MixedCase
                text: qsTr("Choose Folder…")
                onClicked: page.ws.choose()
            }
            Button {
                objectName: "workspaceUseChat"
                visible: page.ws.chosen || page.ws.rootSource === "worktree"
                flat: true
                font.capitalization: Font.MixedCase
                text: qsTr("Use Chat’s Folder")
                onClicked: page.ws.useChatsFolder()
            }
        }

        // The chat's git worktrees (Hermes 1.0, session.worktrees): each opens its checkout.
        ColumnLayout {
            objectName: "workspaceWorktrees"
            visible: !page.reading && !page.reviewing && page.ws.worktrees.length > 0
            Layout.fillWidth: true
            Layout.leftMargin: 16
            Layout.rightMargin: 16
            spacing: 2
            Label { text: qsTr("Worktrees"); font.bold: true }
            Repeater {
                model: page.ws.worktrees
                delegate: ItemDelegate {
                    required property var modelData
                    required property int index
                    objectName: "workspaceWorktree-" + index
                    Layout.fillWidth: true
                    contentItem: ColumnLayout {
                        spacing: 2
                        Label {
                            Layout.fillWidth: true
                            elide: Text.ElideMiddle
                            font.bold: true
                            text: (modelData.branch.length > 0 ? modelData.branch : modelData.path) + "  ·  " + modelData.repo
                        }
                        Label {
                            Layout.fillWidth: true
                            elide: Text.ElideMiddle
                            font: win.monoFont
                            color: theme.colors.muted
                            text: modelData.path
                        }
                        Label {
                            Layout.fillWidth: true
                            visible: modelData.subagentId.length > 0 || modelData.goal.length > 0
                            wrapMode: Text.Wrap
                            color: theme.colors.muted
                            font.pixelSize: 12
                            text: (modelData.subagentId.length > 0 ? qsTr("Subagent") + " " + modelData.subagentId : "")
                                  + (modelData.subagentId.length > 0 && modelData.goal.length > 0 ? "  ·  " : "")
                                  + modelData.goal
                        }
                    }
                    onClicked: page.ws.openWorktree(modelData.path)
                }
            }
        }

        // What's wrong, when something is.
        ColumnLayout {
            objectName: "workspaceProblem"
            visible: !page.reading && page.ws.problem.title !== undefined
            Layout.leftMargin: 16
            Layout.rightMargin: 16
            Label { text: page.ws.problem.title || ""; font.bold: true }
            Label { Layout.fillWidth: true; wrapMode: Text.Wrap; color: theme.colors.muted; text: page.ws.problem.body || "" }
            Button {
                visible: page.ws.root.length === 0
                font.capitalization: Font.MixedCase
                text: qsTr("Choose Folder…")
                onClicked: page.ws.choose()
            }
        }
        ColumnLayout {
            objectName: "workspaceNotGit"
            visible: !page.reading && page.reviewing && page.ws.notGit
            Layout.leftMargin: 16
            Layout.rightMargin: 16
            Label { text: qsTr("Not a Git Folder"); font.bold: true }
            Label { Layout.fillWidth: true; wrapMode: Text.Wrap; color: theme.colors.muted; text: qsTr("Review shows changes in a project that uses Git.") }
            Button { font.capitalization: Font.MixedCase; text: qsTr("Choose Folder…"); onClicked: page.ws.choose() }
        }
        ColumnLayout {
            objectName: "workspaceNoChanges"
            visible: !page.reading && page.reviewing && !page.ws.loading && !page.ws.notGit && page.ws.problem.title === undefined
                     && page.ws.root.length > 0 && page.ws.changes.length === 0
            Layout.leftMargin: 16
            Layout.rightMargin: 16
            Label { text: qsTr("No Changes"); font.bold: true }
            Label { Layout.fillWidth: true; wrapMode: Text.Wrap; color: theme.colors.muted; text: qsTr("Nothing has changed in this folder since the last commit.") }
        }

        // Files: the folder, folders first.
        RowLayout {
            visible: !page.reading && !page.reviewing && page.ws.canGoUp
            Layout.leftMargin: 8
            Button {
                objectName: "workspaceUp"
                flat: true
                font.capitalization: Font.MixedCase
                text: "↑  " + qsTr("Up")
                onClicked: page.ws.up()
            }
            Label { Layout.fillWidth: true; elide: Text.ElideMiddle; color: theme.colors.muted; font: win.monoFont; text: page.ws.dirShown }
        }
        ScrollView {
            id: listScroll
            visible: !page.reading
            Layout.fillWidth: true
            Layout.fillHeight: true
            contentWidth: availableWidth
            ColumnLayout {
                width: listScroll.availableWidth
                spacing: 0
                Repeater {
                    model: page.reviewing ? [] : page.ws.entries
                    delegate: ItemDelegate {
                        required property var modelData
                        required property int index
                        objectName: "workspaceEntry-" + index
                        Layout.fillWidth: true
                        leftPadding: 16
                        text: (modelData.folder ? "📁  " : "📄  ") + modelData.name + (page.ws.opening === modelData.path ? "  …" : "")
                        onClicked: modelData.folder ? page.ws.openDir(modelData.path) : page.ws.openFile(modelData.path)
                    }
                }
                Repeater {
                    model: page.reviewing ? page.ws.changes : []
                    delegate: ItemDelegate {
                        required property var modelData
                        required property int index
                        objectName: "workspaceChange-" + index
                        Layout.fillWidth: true
                        leftPadding: 16
                        rightPadding: 16
                        onClicked: page.ws.openChange(modelData.path, modelData.staged)
                        contentItem: RowLayout {
                            Label { text: modelData.letter; font.bold: true; Layout.preferredWidth: 18; color: modelData.letter === "D" ? theme.colors.red : modelData.letter === "A" || modelData.letter === "?" ? theme.colors.green : theme.colors.yellow }
                            Label { text: modelData.path; Layout.fillWidth: true; elide: Text.ElideMiddle; font: win.monoFont }
                            Label { text: modelData.staged ? qsTr("Staged") : ""; color: theme.colors.muted }
                            Label { text: modelData.counts; color: theme.colors.muted; font: win.monoFont }
                        }
                    }
                }
            }
        }

        // A file or a diff, read-only.
        ColumnLayout {
            objectName: "workspaceFile"
            visible: page.reading
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.leftMargin: 16
            Layout.rightMargin: 16
            spacing: 4
            Label { text: page.ws.file.name || ""; font.bold: true; font.pixelSize: 16 }
            Label { color: theme.colors.muted; font: win.monoFont; elide: Text.ElideMiddle; Layout.fillWidth: true; text: page.ws.file.path || "" }
            Label {
                objectName: "workspaceNotice"
                visible: (page.ws.file.notice || "").length > 0
                color: theme.colors.orange
                text: page.ws.file.notice || ""
            }
            Label {
                visible: page.ws.file.status === "loading" || page.ws.file.status === "failed"
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: page.ws.file.status === "failed" ? theme.colors.red : theme.colors.muted
                text: page.ws.file.status === "loading" ? qsTr("Loading…") : qsTr("Couldn’t open this file.") + " " + (page.ws.file.reason || "")
            }
            // A CSV or TSV file, or an Excel workbook, as a grid (HQ 2's spreadsheet viewer).
            SheetGrid {
                objectName: "workspaceSheetGrid"
                name: "workspaceSheet"
                visible: page.ws.file.status === "ok" && !!page.ws.file.sheet && !!page.ws.file.sheet.headers && page.ws.file.diff !== true
                Layout.fillWidth: true
                Layout.fillHeight: true
                sheet: page.ws.file.sheet || ({})
                book: page.ws.file.workbook || []
            }
            ScrollView {
                id: textScroll
                visible: page.ws.file.status === "ok" && !(page.ws.file.sheet && page.ws.file.sheet.headers && page.ws.file.diff !== true)
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                // A diff by lines, added ones tinted green and removed ones red; a file as one block.
                ColumnLayout {
                    spacing: 0
                    Repeater {
                        model: page.reading && page.ws.file.diff === true ? (page.ws.file.text || "").split("\n") : []
                        delegate: Label {
                            required property string modelData
                            required property int index
                            objectName: "workspaceDiffLine-" + index
                            font: win.monoFont
                            textFormat: Text.PlainText
                            text: modelData.length > 0 ? modelData : " "
                            color: modelData.startsWith("+") && !modelData.startsWith("+++") ? theme.colors.green
                                 : modelData.startsWith("-") && !modelData.startsWith("---") ? theme.colors.red
                                 : modelData.startsWith("@@") ? theme.colors.cyan : theme.foreground
                        }
                    }
                    TextEdit {
                        objectName: "workspaceText"
                        visible: page.ws.file.diff !== true
                        readOnly: true
                        selectByMouse: true
                        font: win.monoFont
                        color: theme.foreground
                        selectionColor: theme.colors.selection
                        textFormat: TextEdit.PlainText
                        text: page.ws.file.diff !== true ? (page.ws.file.text || "") : ""
                    }
                }
            }
        }
    }
}
