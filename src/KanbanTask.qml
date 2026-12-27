// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import QtQuick.Layouts

// A task's sheet (HQ's spec 1x-pages §4.6): its status, the usual next step, who runs it and its priority, what it
// waits on, its description, its result, and its comments, activity and runs. Read again every 30 s while open.
Dialog {
    id: sheet
    objectName: "kanbanSheet"
    readonly property var kanban: backend.kanban
    readonly property var d: kanban.detail
    readonly property bool ready: d.id !== undefined
    property bool editing: false
    property int tab: 0
    // The log is read often only while its tab shows.
    onTabChanged: kanban.watchLog(tab === 3 && visible)
    signal askDelete(string id)

    function busy(key) { return kanban.busy.indexOf(key) >= 0 }
    function tone(status) {
        switch (status) {
        case "blocked": return theme.colors.red
        case "scheduled": return theme.colors.magenta
        case "ready": return theme.colors.blue
        case "running": return theme.colors.green
        case "review": return theme.colors.orange
        case "todo": return theme.foreground
        default: return theme.colors.muted
        }
    }

    title: qsTr("Task")
    parent: Overlay.overlay
    anchors.centerIn: parent
    modal: true
    width: Math.min(parent ? parent.width - 40 : 620, 620)
    height: parent ? parent.height - 40 : 700
    padding: 16
    onClosed: {
        editing = false
        tab = 0
        kanban.closeTask()
    }
    background: Rectangle {
        color: theme.background
        border.color: theme.colors.selection
        radius: theme.radius
    }
    Connections {
        target: sheet.kanban
        // The sheet shows while a task is open, and goes when none is.
        function onDetailChanged() {
            if (sheet.kanban.openTask.length > 0 && !sheet.visible)
                sheet.open()
            else if (sheet.kanban.openTask.length === 0 && sheet.visible)
                sheet.close()
        }
        function onSheetSaved(key) {
            if (key === "body")
                sheet.editing = false
            else if (key === "comment")
                commentField.text = ""
        }
    }

    header: RowLayout {
        spacing: 8
        Label {
            Layout.leftMargin: 16
            Layout.topMargin: 12
            Layout.fillWidth: true
            text: qsTr("Task")
            font.bold: true
        }
        ToolButton {
            id: moreButton
            objectName: "kanbanSheetMore"
            Layout.topMargin: 8
            text: "⋯"
            enabled: sheet.ready
            Accessible.name: qsTr("More")
            onClicked: moreMenu.popup(moreButton, 0, moreButton.height)
            Menu {
                id: moreMenu
                MenuItem {
                    text: qsTr("Copy Title")
                    onTriggered: backend.copyText(sheet.d.title)
                }
                MenuItem {
                    text: qsTr("Copy Task ID")
                    onTriggered: backend.copyText(sheet.d.id)
                }
                MenuSeparator {}
                MenuItem {
                    objectName: "kanbanSheetArchive"
                    text: qsTr("Archive")
                    onTriggered: {
                        const id = sheet.d.id
                        sheet.close()
                        sheet.kanban.archive(id)
                    }
                }
                MenuItem {
                    objectName: "kanbanSheetDelete"
                    text: qsTr("Delete Task…")
                    onTriggered: {
                        const id = sheet.d.id
                        sheet.close()
                        sheet.askDelete(id)
                    }
                }
            }
        }
        ToolButton {
            objectName: "kanbanSheetClose"
            Layout.topMargin: 8
            Layout.rightMargin: 8
            text: "✕"
            Accessible.name: qsTr("Close Task")
            onClicked: sheet.close()
        }
    }

    // Loading, or a task that couldn't be read.
    ColumnLayout {
        anchors.centerIn: parent
        visible: !sheet.ready
        BusyIndicator {
            Layout.alignment: Qt.AlignHCenter
            visible: sheet.kanban.detailError.length === 0
            running: visible
        }
        Label {
            objectName: "kanbanSheetError"
            Layout.alignment: Qt.AlignHCenter
            visible: sheet.kanban.detailError.length > 0
            text: qsTr("Couldn’t Load This Task")
            font.bold: true
        }
        Label {
            Layout.alignment: Qt.AlignHCenter
            visible: sheet.kanban.detailError.length > 0
            text: sheet.kanban.detailError
            color: theme.colors.muted
        }
    }

    ScrollView {
        anchors.fill: parent
        visible: sheet.ready
        contentWidth: availableWidth
        ColumnLayout {
            width: parent.width
            spacing: 10

            // The status button, the title and what the status means.
            Button {
                id: statusButton
                objectName: "kanbanSheetStatus"
                flat: true
                font.capitalization: Font.MixedCase
                text: (sheet.d.statusLabel || "") + "  ▾"
                contentItem: RowLayout {
                    spacing: 8
                    Rectangle {
                        width: 8
                        height: 8
                        radius: 4
                        color: sheet.tone(sheet.d.status)
                    }
                    Label { text: statusButton.text }
                }
                onClicked: statusMenu.popup(statusButton, 0, statusButton.height)
                Menu {
                    id: statusMenu
                    title: qsTr("Move To")
                    Instantiator {
                        model: sheet.d.targets || []
                        delegate: MenuItem {
                            objectName: "kanbanSheetMove-" + modelData.status
                            text: modelData.label
                            enabled: modelData.enabled
                            checkable: true
                            checked: modelData.current
                            onTriggered: if (!modelData.current) sheet.kanban.move(sheet.d.id, modelData.status)
                        }
                        onObjectAdded: (index, object) => statusMenu.insertItem(index, object)
                        onObjectRemoved: (index, object) => statusMenu.removeItem(object)
                    }
                }
            }
            TextEdit {
                objectName: "kanbanSheetTitle"
                Layout.fillWidth: true
                text: sheet.d.title || ""
                readOnly: true
                selectByMouse: true
                wrapMode: TextEdit.Wrap
                color: theme.foreground
                font.pixelSize: 22
                font.bold: true
            }
            Label {
                objectName: "kanbanSheetLine"
                Layout.fillWidth: true
                text: sheet.d.line || ""
                color: sheet.d.status === "blocked" ? theme.colors.red : theme.colors.muted
                wrapMode: Text.Wrap
            }

            // The usual next step, and a word when nobody will run it.
            Label {
                objectName: "kanbanSheetWontRun"
                Layout.fillWidth: true
                visible: !!sheet.d.wontRun
                text: qsTr("No one is assigned and this board has no default bot, so this task won’t run. Assign it to a bot.")
                color: theme.colors.red
                wrapMode: Text.Wrap
            }
            AccentButton {
                objectName: "kanbanSheetQuick"
                visible: !!sheet.d.quick
                text: sheet.d.quick ? sheet.d.quick.label : ""
                onClicked: sheet.kanban.move(sheet.d.id, sheet.d.quick.to)
            }

            // What the board noticed about the task, with what can be done about it.
            Repeater {
                model: sheet.d.diagnostics || []
                delegate: Rectangle {
                    id: note
                    required property var modelData
                    required property int index
                    objectName: "kanbanSheetNote-" + index
                    property bool more: false
                    Layout.fillWidth: true
                    implicitHeight: noteColumn.implicitHeight + 20
                    radius: theme.radius
                    color: Qt.rgba(theme.colors.orange.r, theme.colors.orange.g, theme.colors.orange.b, 0.12)
                    border.color: modelData.error ? theme.colors.red : theme.colors.orange
                    ColumnLayout {
                        id: noteColumn
                        anchors.fill: parent
                        anchors.margins: 10
                        spacing: 4
                        Label {
                            Layout.fillWidth: true
                            text: note.modelData.title
                            font.bold: true
                            wrapMode: Text.Wrap
                        }
                        Label {
                            Layout.fillWidth: true
                            visible: note.modelData.detail.length > 0
                            text: note.more || note.modelData.detail.length <= 180 ? note.modelData.detail
                                                                                   : note.modelData.detail.substring(0, 180) + "…"
                            wrapMode: Text.Wrap
                        }
                        Button {
                            visible: note.modelData.detail.length > 180
                            flat: true
                            font.capitalization: Font.MixedCase
                            text: note.more ? qsTr("Show Less") : qsTr("Show More")
                            onClicked: note.more = !note.more
                        }
                        Flow {
                            Layout.fillWidth: true
                            spacing: 6
                            Repeater {
                                model: note.modelData.actions
                                delegate: Button {
                                    required property var modelData
                                    required property int index
                                    objectName: "kanbanSheetNote-" + note.index + "-" + index
                                    font.capitalization: Font.MixedCase
                                    text: modelData.label
                                    onClicked: {
                                        if (modelData.kind === "cli_hint")
                                            backend.copyText(modelData.command)
                                        else
                                            sheet.kanban.runAction(modelData.kind)
                                    }
                                }
                            }
                        }
                    }
                }
            }

            // The facts.
            GridLayout {
                Layout.fillWidth: true
                Layout.topMargin: 6
                columns: 2
                columnSpacing: 16
                rowSpacing: 6
                Label { text: qsTr("Assigned To"); color: theme.colors.muted }
                Button {
                    id: assigneeButton
                    objectName: "kanbanSheetAssignee"
                    flat: true
                    font.capitalization: Font.MixedCase
                    text: (sheet.d.assigneeName || "") + "  ▾"
                    onClicked: assignMenu.popup(assigneeButton, 0, assigneeButton.height)
                    Menu {
                        id: assignMenu
                        Instantiator {
                            model: sheet.kanban.profiles
                            delegate: MenuItem {
                                objectName: "kanbanSheetAssign-" + modelData.profile
                                text: modelData.name
                                checkable: true
                                checked: sheet.d.assignee === modelData.profile
                                onTriggered: sheet.kanban.assign(sheet.d.id, modelData.profile)
                            }
                            onObjectAdded: (index, object) => assignMenu.insertItem(index, object)
                            onObjectRemoved: (index, object) => assignMenu.removeItem(object)
                        }
                    }
                }
                Label { text: qsTr("Priority"); color: theme.colors.muted }
                RowLayout {
                    SpinBox {
                        id: priorityField
                        objectName: "kanbanSheetPriority"
                        from: 0
                        to: 1000
                        editable: true
                        enabled: !sheet.busy("priority")
                        value: sheet.d.priority || 0
                        onValueModified: sheet.kanban.setPriority(value)
                    }
                    Label {
                        text: qsTr("Higher goes first.")
                        color: theme.colors.muted
                        font.pixelSize: 12
                    }
                }
                Label { visible: !!sheet.d.runningFor; text: qsTr("Running For"); color: theme.colors.muted }
                Label { visible: !!sheet.d.runningFor; text: sheet.d.runningFor || "" }
                Label { visible: !!sheet.d.finished; text: qsTr("Finished"); color: theme.colors.muted }
                Label { visible: !!sheet.d.finished; text: sheet.d.finished || "" }
                Label { visible: !!sheet.d.created; text: qsTr("Created"); color: theme.colors.muted }
                Label { objectName: "kanbanSheetCreated"; visible: !!sheet.d.created; text: sheet.d.created || "" }
                Label { visible: !!sheet.d.createdBy; text: qsTr("Created By"); color: theme.colors.muted }
                Label { visible: !!sheet.d.createdBy; text: sheet.d.createdBy || "" }
                Label { visible: (sheet.d.failures || 0) > 0; text: qsTr("Failed Runs in a Row"); color: theme.colors.muted }
                Label { visible: (sheet.d.failures || 0) > 0; text: sheet.d.failures || 0; color: theme.colors.red }
                Label { text: qsTr("Model"); color: theme.colors.muted }
                Label {
                    objectName: "kanbanSheetModel"
                    Layout.fillWidth: true
                    text: sheet.d.model || ""
                    wrapMode: Text.Wrap
                }
                Label { visible: !!(sheet.d.workspace || ""); text: qsTr("Workspace"); color: theme.colors.muted }
                Button {
                    objectName: "kanbanSheetWorkspace"
                    visible: !!(sheet.d.workspace || "")
                    flat: true
                    Layout.fillWidth: true
                    Accessible.name: qsTr("Workspace: %1. Copies the path").arg(sheet.d.workspace || "")
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Copies the path")
                    onClicked: backend.copyText(sheet.d.workspace)
                    contentItem: Label {
                        text: sheet.d.workspace || ""
                        font.family: "monospace"
                        font.pixelSize: 12
                        wrapMode: Text.WrapAnywhere
                        horizontalAlignment: Text.AlignLeft
                        color: theme.foreground
                    }
                }
                Label { text: qsTr("Task ID"); color: theme.colors.muted }
                TextEdit {
                    objectName: "kanbanSheetTaskId"
                    Layout.fillWidth: true
                    readOnly: true
                    selectByMouse: true
                    text: sheet.d.id || ""
                    color: theme.colors.muted
                    font.family: "monospace"
                    font.pixelSize: 12
                    wrapMode: TextEdit.WrapAnywhere
                }
            }

            // What it waits on, and what waits on it; each opens in this sheet.
            Repeater {
                model: [{ heading: qsTr("Waiting On"), list: sheet.d.waitingOn || [], name: "kanbanSheetParent-" },
                        { heading: qsTr("Holding Up"), list: sheet.d.holdingUp || [], name: "kanbanSheetChild-" }]
                delegate: ColumnLayout {
                    id: group
                    required property var modelData
                    Layout.fillWidth: true
                    visible: modelData.list.length > 0
                    spacing: 2
                    Label { text: modelData.heading; font.bold: true; Layout.topMargin: 6 }
                    Repeater {
                        model: group.modelData.list
                        delegate: ItemDelegate {
                            required property var modelData
                            required property int index
                            objectName: group.modelData.name + index
                            Layout.fillWidth: true
                            text: modelData.title + (modelData.status ? "  ·  " + modelData.status : "")
                            onClicked: sheet.kanban.openTaskSheet(modelData.id)
                        }
                    }
                }
            }

            // The description, with Edit.
            RowLayout {
                Layout.fillWidth: true
                Layout.topMargin: 6
                Label { Layout.fillWidth: true; text: qsTr("Description"); font.bold: true }
                Button {
                    objectName: "kanbanSheetEdit"
                    flat: true
                    visible: !sheet.editing
                    font.capitalization: Font.MixedCase
                    text: qsTr("Edit")
                    onClicked: {
                        bodyField.text = sheet.d.body || ""
                        sheet.editing = true
                        bodyField.forceActiveFocus()
                    }
                }
            }
            Label {
                objectName: "kanbanSheetBody"
                Layout.fillWidth: true
                visible: !sheet.editing
                text: (sheet.d.body || "").length > 0 ? sheet.d.body : qsTr("No description.")
                color: (sheet.d.body || "").length > 0 ? theme.foreground : theme.colors.muted
                textFormat: Text.MarkdownText
                wrapMode: Text.Wrap
            }
            ScrollView {
                Layout.fillWidth: true
                Layout.preferredHeight: 160
                visible: sheet.editing
                TextArea {
                    id: bodyField
                    objectName: "kanbanSheetBodyField"
                    wrapMode: TextArea.Wrap
                }
            }
            RowLayout {
                visible: sheet.editing
                Item { Layout.fillWidth: true }
                Button {
                    flat: true
                    font.capitalization: Font.MixedCase
                    text: qsTr("Cancel")
                    onClicked: sheet.editing = false
                }
                AccentButton {
                    objectName: "kanbanSheetBodySave"
                    text: qsTr("Save")
                    enabled: !sheet.busy("body")
                    onClicked: sheet.kanban.setBody(bodyField.text)
                }
            }

            // What came of it.
            Repeater {
                model: [{ heading: qsTr("Result"), text: sheet.d.result || "", mono: false, name: "kanbanSheetResult" },
                        { heading: qsTr("Latest Update"), text: sheet.d.latestUpdate || "", mono: false, name: "kanbanSheetUpdate" },
                        { heading: qsTr("Last Error"), text: sheet.d.lastError || "", mono: true, name: "kanbanSheetLastError" }]
                delegate: ColumnLayout {
                    id: part
                    required property var modelData
                    Layout.fillWidth: true
                    visible: modelData.text.length > 0
                    Label { text: modelData.heading; font.bold: true; Layout.topMargin: 6 }
                    Label {
                        objectName: part.modelData.name
                        Layout.fillWidth: true
                        text: part.modelData.text
                        wrapMode: Text.Wrap
                        font.family: part.modelData.mono ? "monospace" : Qt.application.font.family
                        color: part.modelData.mono ? theme.colors.red : theme.foreground
                    }
                }
            }

            // Its comments, activity and runs.
            TabBar {
                id: tabs
                objectName: "kanbanSheetTabs"
                Layout.fillWidth: true
                Layout.topMargin: 8
                currentIndex: sheet.tab
                onCurrentIndexChanged: sheet.tab = currentIndex
                TabButton {
                    text: (sheet.d.comments || []).length > 0 ? qsTr("Comments %1").arg(sheet.d.comments.length) : qsTr("Comments")
                    font.capitalization: Font.MixedCase
                }
                TabButton {
                    objectName: "kanbanSheetActivityTab"
                    text: qsTr("Activity")
                    font.capitalization: Font.MixedCase
                }
                TabButton {
                    objectName: "kanbanSheetRunsTab"
                    text: qsTr("Runs")
                    font.capitalization: Font.MixedCase
                }
                TabButton {
                    objectName: "kanbanSheetLogTab"
                    text: qsTr("Log")
                    font.capitalization: Font.MixedCase
                }
            }
            ColumnLayout {
                Layout.fillWidth: true
                visible: sheet.tab === 0
                spacing: 8
                Repeater {
                    model: sheet.d.comments || []
                    delegate: ColumnLayout {
                        required property var modelData
                        required property int index
                        objectName: "kanbanSheetComment-" + index
                        Layout.fillWidth: true
                        spacing: 0
                        Label {
                            text: modelData.author + (modelData.ago ? "  ·  " + modelData.ago : "")
                            color: theme.colors.muted
                            font.pixelSize: 12
                        }
                        Label {
                            Layout.fillWidth: true
                            text: modelData.body
                            wrapMode: Text.Wrap
                        }
                    }
                }
                RowLayout {
                    Layout.fillWidth: true
                    TextField {
                        id: commentField
                        objectName: "kanbanSheetCommentField"
                        Layout.fillWidth: true
                        placeholderText: sheet.d.running ? qsTr("Message the bot working on this") : qsTr("Add a comment")
                        enabled: !sheet.busy("comment")
                        selectByMouse: true
                        onAccepted: sheet.kanban.comment(text)
                    }
                    Button {
                        objectName: "kanbanSheetPost"
                        flat: true
                        text: "↑"
                        enabled: commentField.text.trim().length > 0 && !sheet.busy("comment")
                        Accessible.name: qsTr("Post")
                        onClicked: sheet.kanban.comment(commentField.text)
                    }
                }
                Button {
                    objectName: "kanbanSheetRestart"
                    visible: !!sheet.d.running
                    flat: true
                    font.capitalization: Font.MixedCase
                    text: qsTr("Post and Start Over")
                    enabled: commentField.text.trim().length > 0 && !sheet.busy("comment")
                    onClicked: sheet.kanban.comment(commentField.text, true)
                }
                Label {
                    Layout.fillWidth: true
                    text: sheet.d.running ? qsTr("The bot reads new comments while it works.")
                                          : qsTr("Comments are part of what the bot reads when it picks this up.")
                    color: theme.colors.muted
                    font.pixelSize: 12
                    wrapMode: Text.Wrap
                }
            }
            ColumnLayout {
                Layout.fillWidth: true
                visible: sheet.tab === 1
                spacing: 6
                Repeater {
                    model: sheet.d.activity || []
                    delegate: ColumnLayout {
                        required property var modelData
                        required property int index
                        objectName: "kanbanSheetEvent-" + index
                        Layout.fillWidth: true
                        spacing: 0
                        Label {
                            Layout.fillWidth: true
                            text: modelData.label + (modelData.ago ? "  ·  " + modelData.ago : "")
                            wrapMode: Text.Wrap
                        }
                        Label {
                            Layout.fillWidth: true
                            visible: modelData.detail.length > 0
                            text: modelData.detail
                            color: theme.colors.muted
                            font.pixelSize: 12
                            wrapMode: Text.Wrap
                        }
                    }
                }
            }
            ColumnLayout {
                Layout.fillWidth: true
                visible: sheet.tab === 2
                spacing: 6
                Label {
                    visible: (sheet.d.runs || []).length === 0
                    text: qsTr("No runs yet.")
                    color: theme.colors.muted
                }
                Repeater {
                    model: sheet.d.runs || []
                    delegate: ColumnLayout {
                        required property var modelData
                        required property int index
                        objectName: "kanbanSheetRun-" + index
                        Layout.fillWidth: true
                        spacing: 0
                        Label {
                            text: modelData.words + (modelData.ago ? "  ·  " + modelData.ago : "")
                            color: modelData.failed ? theme.colors.red : theme.foreground
                        }
                        Label {
                            Layout.fillWidth: true
                            visible: modelData.detail.length > 0
                            text: modelData.detail
                            color: modelData.failed ? theme.colors.red : theme.colors.muted
                            font.pixelSize: 12
                            wrapMode: Text.Wrap
                        }
                    }
                }
            }
            ColumnLayout {
                Layout.fillWidth: true
                visible: sheet.tab === 3
                spacing: 4
                Label {
                    visible: !sheet.kanban.logExists
                    text: qsTr("No log yet.")
                    color: theme.colors.muted
                }
                Label {
                    visible: sheet.kanban.logTruncated
                    text: qsTr("Showing the end of the log.")
                    color: theme.colors.muted
                    font.pixelSize: 12
                }
                TextEdit {
                    objectName: "kanbanSheetLog"
                    Layout.fillWidth: true
                    visible: sheet.kanban.logExists
                    text: sheet.kanban.log
                    readOnly: true
                    selectByMouse: true
                    wrapMode: TextEdit.WrapAnywhere
                    font.family: "monospace"
                    font.pixelSize: 12
                    color: theme.foreground
                }
            }

            // Attachments: files that go to the bot with the task (spec 3x-morepages §4).
            ColumnLayout {
                objectName: "kanbanSheetAttachments"
                Layout.fillWidth: true
                Layout.topMargin: 8
                visible: sheet.d.attachments !== undefined
                spacing: 6
                Label { text: qsTr("Attachments"); font.bold: true }
                Repeater {
                    model: sheet.d.attachments || []
                    delegate: ItemDelegate {
                        id: attRow
                        required property var modelData
                        required property int index
                        objectName: "kanbanSheetAttachment-" + index
                        Layout.fillWidth: true
                        enabled: !sheet.busy("attachment-" + modelData.id)
                        onClicked: sheet.kanban.openAttachment(modelData.id)
                        contentItem: RowLayout {
                            spacing: 10
                            Label {
                                text: attRow.modelData.glyph
                                font.pixelSize: 20
                                Layout.preferredWidth: 26
                                horizontalAlignment: Text.AlignHCenter
                            }
                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 0
                                Label {
                                    Layout.fillWidth: true
                                    text: attRow.modelData.filename
                                    elide: Text.ElideMiddle
                                    font.bold: true
                                }
                                Label {
                                    Layout.fillWidth: true
                                    visible: attRow.modelData.size.length > 0
                                    text: attRow.modelData.size
                                    color: theme.colors.muted
                                    font.pixelSize: 12
                                }
                            }
                            BusyIndicator {
                                visible: sheet.busy("attachment-" + attRow.modelData.id)
                                running: visible
                                Layout.preferredWidth: 20
                                Layout.preferredHeight: 20
                            }
                        }
                    }
                }
                Label {
                    objectName: "kanbanSheetAttachmentsEmpty"
                    Layout.fillWidth: true
                    visible: (sheet.d.attachments || []).length === 0
                    text: qsTr("Files you add here go to the bot with the task.")
                    color: theme.colors.muted
                    font.pixelSize: 12
                    wrapMode: Text.Wrap
                }
                Button {
                    id: addAttachmentButton
                    objectName: "kanbanSheetAddAttachment"
                    Layout.fillWidth: true
                    flat: true
                    visible: backend.status === "connected"
                    enabled: !sheet.busy("upload")
                    text: sheet.busy("upload") ? qsTr("Adding…") : qsTr("Add Attachment")
                    onClicked: attachmentPicker.open()
                    contentItem: RowLayout {
                        spacing: 10
                        Label {
                            text: "+"
                            color: theme.colors.green
                            font.pixelSize: 20
                            font.bold: true
                            Layout.preferredWidth: 26
                            horizontalAlignment: Text.AlignHCenter
                        }
                        Label {
                            text: addAttachmentButton.text
                            color: theme.accent
                            font.bold: true
                            Layout.fillWidth: true
                        }
                        BusyIndicator {
                            visible: sheet.busy("upload")
                            running: visible
                            Layout.preferredWidth: 20
                            Layout.preferredHeight: 20
                        }
                    }
                }
                FileDialog {
                    id: attachmentPicker
                    objectName: "kanbanAttachmentPicker"
                    title: qsTr("Add Attachment")
                    fileMode: FileDialog.OpenFile
                    onAccepted: sheet.kanban.addAttachment(selectedFile)
                }
            }

            // Estimate Effort: a model call only on an explicit tap.
            ColumnLayout {
                Layout.fillWidth: true
                Layout.topMargin: 8
                spacing: 4
                Button {
                    id: estimateButton
                    objectName: "kanbanSheetEstimate"
                    Layout.fillWidth: true
                    flat: true
                    enabled: !sheet.busy("estimate") && (sheet.d.estimate || "").length === 0
                    text: (sheet.d.estimate || "").length > 0 ? sheet.d.estimate
                          : sheet.busy("estimate") ? qsTr("Estimating…") : qsTr("Estimate Effort")
                    onClicked: sheet.kanban.runEstimate()
                    contentItem: RowLayout {
                        spacing: 8
                        BusyIndicator {
                            visible: sheet.busy("estimate")
                            running: visible
                            Layout.preferredWidth: 18
                            Layout.preferredHeight: 18
                        }
                        Label {
                            Layout.fillWidth: true
                            text: estimateButton.text
                            color: (sheet.d.estimate || "").length > 0 ? theme.foreground : theme.accent
                            font.bold: true
                        }
                    }
                }
                Label {
                    objectName: "kanbanSheetEstimateNote"
                    Layout.fillWidth: true
                    visible: (sheet.d.estimate || "").length === 0
                    text: qsTr("Asks a model for a rough size of the work.")
                    color: theme.colors.muted
                    font.pixelSize: 12
                    wrapMode: Text.Wrap
                }
            }
        }
    }
}
