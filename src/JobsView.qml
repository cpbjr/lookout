// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// The Jobs page (HQ's spec 1x-pages §3): every bot's jobs in sections, a search, and a job's detail with its run
// history. Run Now and Delete are asked about first; Pause and Resume aren't.
Item {
    id: page
    objectName: "jobsView"
    readonly property var jobs: backend.jobs
    readonly property bool inDetail: jobs.openKey.length > 0
    readonly property var inboxRows: jobs.inboxFilter === "unread" ? jobs.inboxItems.filter(i => i.unread) : jobs.inboxItems

    function askRun(key) {
        const q = jobs.runQuestion(key)
        jobQuestion.ask(q.title, q.description, qsTr("Run"), () => jobs.runNow(key))
    }
    function askDelete(key) {
        jobQuestion.ask(qsTr("Delete Job?"),
                        qsTr("This will remove “%1” permanently. It will stop firing immediately.").arg(jobs.titleOf(key)),
                        qsTr("Delete Job"), () => jobs.remove(key))
    }

    JobEditor {}

    Menu {
        id: jobMenu
        objectName: "jobMenu"
        property string jobKey: ""
        property bool paused: false
        property bool busy: false
        function show(from, key, x, y) {
            jobKey = key
            paused = jobs.isPaused(key)
            busy = from.busy
            popup(from, x, y)
        }
        MenuItem {
            objectName: "jobRunNow"
            text: qsTr("Run Now")
            enabled: !jobMenu.busy
            onTriggered: page.askRun(jobMenu.jobKey)
        }
        MenuItem {
            objectName: "jobPause"
            text: jobMenu.paused ? qsTr("Resume") : qsTr("Pause")
            enabled: !jobMenu.busy
            onTriggered: jobs.setPaused(jobMenu.jobKey, !jobMenu.paused)
        }
        MenuItem {
            objectName: "jobEdit"
            text: qsTr("Edit Job…")
            onTriggered: jobs.beginEdit(jobMenu.jobKey)
        }
        MenuSeparator {}
        MenuItem {
            objectName: "jobDelete"
            text: qsTr("Delete Job…")
            onTriggered: page.askDelete(jobMenu.jobKey)
        }
    }

    Menu {
        id: inboxMenu
        objectName: "inboxMenu"
        property string sessionId: ""
        property bool unread: false
        function show(from, item, x, y) {
            sessionId = item.sessionId
            unread = item.unread
            popup(from, x, y)
        }
        MenuItem {
            objectName: "inboxMarkRead"
            text: inboxMenu.unread ? qsTr("Mark Read") : qsTr("Mark Unread")
            onTriggered: jobs.setInboxItemRead(inboxMenu.sessionId, inboxMenu.unread)
        }
    }

    Dialog {
        id: jobQuestion
        objectName: "jobQuestion"
        property var action: null
        property string body: ""
        property string yes: ""
        function ask(heading, words, button, then) {
            title = heading
            body = words
            yes = button
            action = then
            open()
        }
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        width: Math.min(page.width, 420)
        background: Rectangle {
            color: theme.background
            border.color: theme.colors.selection
            radius: theme.radius
        }
        Label {
            width: parent.width
            text: jobQuestion.body
            wrapMode: Text.Wrap
        }
        footer: DialogButtonBox {
            Button {
                text: qsTr("Cancel")
                flat: true
                font.capitalization: Font.MixedCase
                DialogButtonBox.buttonRole: DialogButtonBox.RejectRole
            }
            AccentButton {
                objectName: "jobQuestionYes"
                text: jobQuestion.yes
                DialogButtonBox.buttonRole: DialogButtonBox.AcceptRole
            }
        }
        onAccepted: if (action) action()
    }

    // The list.
    ColumnLayout {
        anchors.fill: parent
        visible: !page.inDetail && !jobs.inboxShown
        spacing: 8
        RowLayout {
            Layout.fillWidth: true
            TextField {
                id: jobSearch
                objectName: "jobSearch"
                Layout.fillWidth: true
                placeholderText: qsTr("Search jobs")
                selectByMouse: true
                onTextChanged: jobs.search = text
            }
            Button {
                objectName: "jobsInboxButton"
                visible: jobs.inboxSupported
                flat: true
                focusPolicy: Qt.NoFocus
                text: jobs.inboxUnread > 0 ? qsTr("Inbox · %1").arg(jobs.inboxUnread) : qsTr("Inbox")
                enabled: backend.status === "connected"
                Accessible.name: jobs.inboxUnread > 0 ? qsTr("Inbox, %1 unread").arg(jobs.inboxUnread) : qsTr("Inbox")
                ToolTip.visible: hovered
                ToolTip.text: Accessible.name
                onClicked: jobs.openInbox()
            }
            Button {
                objectName: "newJobButton"
                flat: true
                focusPolicy: Qt.NoFocus
                text: "+"
                enabled: backend.status === "connected"
                Accessible.name: qsTr("New Job")
                ToolTip.visible: hovered
                ToolTip.text: qsTr("New Job")
                onClicked: jobs.beginNew()
            }
            Label {
                objectName: "jobCount"
                text: jobs.search.length > 0 ? qsTr("%1 of %n jobs", "", jobs.total).arg(jobList.count) : qsTr("%n jobs", "", jobs.total)
                color: theme.colors.muted
            }
        }
        ListView {
            id: jobList
            objectName: "jobList"
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            model: jobs.jobs
            ScrollBar.vertical: ScrollBar {}
            // Jobs exist but none match and no blueprint does: the empty page with the ways to make one.
            header: ColumnLayout {
                objectName: "jobsNoJobsHeader"
                width: jobList.width
                visible: jobList.count === 0 && !jobs.loading && jobs.error.length === 0
                         && jobs.search.length === 0 && jobs.blueprints.length > 0
                spacing: 8
                Label {
                    Layout.fillWidth: true
                    Layout.topMargin: 32
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.Wrap
                    font.bold: true
                    text: qsTr("No Jobs")
                }
                Label {
                    objectName: "jobsEmptyWithBlueprints"
                    Layout.fillWidth: true
                    Layout.leftMargin: 16
                    Layout.rightMargin: 16
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.Wrap
                    color: theme.colors.muted
                    text: qsTr("Jobs run a prompt on a schedule. Press + to make one, or start from a blueprint below.")
                }
            }
            // Blueprints: job templates that open New Job with their own fields (HQ's spec 3x-jobs §6.6).
            footer: ColumnLayout {
                objectName: "jobsBlueprints"
                width: jobList.width
                visible: jobs.blueprints.length > 0
                spacing: 0
                RowLayout {
                    Layout.fillWidth: true
                    Layout.topMargin: 12
                    Layout.leftMargin: 12
                    Layout.rightMargin: 12
                    Label { Layout.fillWidth: true; text: qsTr("Blueprints"); font.bold: true; color: theme.colors.muted }
                    Label { text: jobs.blueprints.length; color: theme.colors.muted }
                }
                Repeater {
                    model: jobs.blueprints
                    delegate: ItemDelegate {
                        required property var modelData
                        required property int index
                        objectName: "blueprintRow-" + index
                        width: jobList.width
                        topPadding: 12
                        bottomPadding: 12
                        onClicked: jobs.beginNew("", modelData.key)
                        contentItem: RowLayout {
                            spacing: 8
                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 2
                                Label {
                                    objectName: "blueprintTitle-" + index
                                    Layout.fillWidth: true
                                    text: modelData.title
                                    font.pixelSize: 15
                                    wrapMode: Text.Wrap
                                    maximumLineCount: 2
                                    elide: Text.ElideRight
                                }
                                Label {
                                    objectName: "blueprintDescription-" + index
                                    Layout.fillWidth: true
                                    text: modelData.description
                                    visible: text.length > 0
                                    color: theme.colors.muted
                                    font.pixelSize: 12
                                    wrapMode: Text.Wrap
                                    maximumLineCount: 2
                                    elide: Text.ElideRight
                                }
                            }
                            Label { text: "›"; color: theme.colors.muted }
                        }
                    }
                }
            }
            delegate: Column {
                id: entry
                required property int index
                required property string jobKey
                required property string title
                required property string subtitle
                required property string section
                required property int sectionCount
                required property bool first
                required property bool paused
                required property bool failed
                required property bool busy
                required property bool folded
                required property bool running
                width: jobList.width
                // A heading over a section's first row; Completed is folded behind a row of its own.
                RowLayout {
                    visible: entry.first
                    width: parent.width
                    height: visible ? implicitHeight + 16 : 0
                    Label {
                        Layout.topMargin: 12
                        Layout.fillWidth: true
                        text: entry.section
                        font.bold: true
                        color: entry.section === "Needs Attention" ? theme.colors.red : theme.colors.muted
                    }
                    Label {
                        Layout.topMargin: 12
                        text: entry.sectionCount
                        color: theme.colors.muted
                    }
                }
                ItemDelegate {
                    objectName: "jobsShowCompleted"
                    visible: entry.first && entry.folded
                    width: parent.width
                    text: qsTr("Show %n Completed", "", entry.sectionCount) + "  ▾"
                    onClicked: jobs.showCompleted = true
                }
                ItemDelegate {
                    id: jobRow
                    objectName: "jobRow-" + entry.index
                    readonly property bool busy: entry.busy
                    visible: !entry.folded
                    width: parent.width
                    topPadding: 12
                    bottomPadding: 12
                    onClicked: jobs.open(entry.jobKey)
                    TapHandler {
                        acceptedButtons: Qt.RightButton
                        onTapped: (point) => jobMenu.show(jobRow, entry.jobKey, point.position.x, point.position.y)
                    }
                    contentItem: RowLayout {
                        spacing: 8
                        opacity: entry.paused ? 0.55 : 1
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 2
                            Label {
                                Layout.fillWidth: true
                                text: entry.title
                                font.pixelSize: 15
                                wrapMode: Text.Wrap
                                maximumLineCount: 2
                                elide: Text.ElideRight
                            }
                            Label {
                                Layout.fillWidth: true
                                text: entry.subtitle
                                color: entry.busy ? theme.accent : entry.failed ? theme.colors.red : theme.colors.muted
                                font.pixelSize: 12
                                elide: Text.ElideRight
                            }
                        }
                        Button {
                            objectName: "jobActions-" + entry.index
                            flat: true
                            focusPolicy: Qt.NoFocus
                            text: "⋯"
                            Accessible.name: qsTr("Actions for %1").arg(entry.title)
                            onClicked: jobMenu.show(jobRow, entry.jobKey, x, height)
                        }
                    }
                }
            }
            // Nothing to show: why, or how to get some.
            ColumnLayout {
                anchors.centerIn: parent
                width: parent.width * 0.7
                visible: jobList.count === 0 && !jobs.loading
                         && (jobs.error.length > 0 || jobs.search.length > 0 || jobs.blueprints.length === 0)
                spacing: 8
                Label {
                    objectName: "jobsEmpty"
                    Layout.fillWidth: true
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.Wrap
                    font.bold: true
                    text: jobs.error.length > 0 ? qsTr("Couldn't Load Jobs")
                        : jobs.search.length > 0 ? qsTr("No Results for “%1”").arg(jobs.search) : qsTr("No Jobs")
                }
                Label {
                    Layout.fillWidth: true
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.Wrap
                    color: theme.colors.muted
                    text: jobs.error.length > 0 ? jobs.error
                        : jobs.search.length > 0 ? qsTr("Check the spelling, or try another word.") : qsTr("Jobs run a prompt on a schedule.")
                }
                Button {
                    objectName: "jobsRetry"
                    Layout.alignment: Qt.AlignHCenter
                    visible: jobs.error.length > 0
                    text: qsTr("Try Again")
                    onClicked: jobs.refresh()
                }
            }
        }
    }

    // A job's detail.
    ScrollView {
        id: detailScroll
        objectName: "jobDetail"
        anchors.fill: parent
        visible: page.inDetail && !jobs.inboxShown
        contentWidth: availableWidth
        readonly property var d: jobs.detail
        ColumnLayout {
            width: detailScroll.availableWidth
            spacing: 10
            RowLayout {
                Layout.fillWidth: true
                Button {
                    objectName: "jobBack"
                    flat: true
                    font.capitalization: Font.MixedCase
                    text: "‹ " + qsTr("Jobs")
                    onClicked: jobs.closeDetail()
                }
                Item { Layout.fillWidth: true }
                Button {
                    objectName: "jobEditButton"
                    flat: true
                    font.capitalization: Font.MixedCase
                    text: qsTr("Edit")
                    onClicked: jobs.beginEdit(jobs.openKey)
                }
            }
            Label {
                objectName: "jobTitle"
                Layout.fillWidth: true
                text: detailScroll.d.title || ""
                font.pixelSize: 24
                font.bold: true
                wrapMode: Text.Wrap
            }
            TextEdit {
                visible: (detailScroll.d.rawName || "").length > 0
                Layout.fillWidth: true
                text: detailScroll.d.rawName || ""
                readOnly: true
                selectByMouse: true
                color: theme.colors.muted
            }
            Label {
                objectName: "jobStatus"
                text: (detailScroll.d.status || "") + (detailScroll.d.scriptOnly ? "  ·  " + qsTr("Script") : "")
                color: detailScroll.d.failed ? theme.colors.red : theme.colors.muted
            }
            RowLayout {
                spacing: 8
                AccentButton {
                    objectName: "jobRunButton"
                    text: detailScroll.d.busy ? qsTr("Running…") : qsTr("Run Now")
                    enabled: !detailScroll.d.busy
                    onClicked: page.askRun(jobs.openKey)
                }
                Button {
                    objectName: "jobPauseButton"
                    font.capitalization: Font.MixedCase
                    text: detailScroll.d.paused ? qsTr("Resume") : qsTr("Pause")
                    enabled: !detailScroll.d.busy
                    onClicked: jobs.setPaused(jobs.openKey, !detailScroll.d.paused)
                }
            }
            Rectangle {
                objectName: "jobError"
                visible: (detailScroll.d.lastError || "").length > 0
                Layout.fillWidth: true
                implicitHeight: errorColumn.implicitHeight + 20
                radius: theme.radius
                color: "transparent"
                border.color: theme.colors.red
                ColumnLayout {
                    id: errorColumn
                    anchors.fill: parent
                    anchors.margins: 10
                    Label {
                        Layout.fillWidth: true
                        text: qsTr("Last run failed: %1").arg(detailScroll.d.lastError || "")
                        color: theme.colors.red
                        wrapMode: Text.Wrap
                    }
                    RowLayout {
                        Button {
                            objectName: "jobErrorEdit"
                            flat: true
                            font.capitalization: Font.MixedCase
                            text: qsTr("Edit Job")
                            onClicked: jobs.beginEdit(jobs.openKey)
                        }
                        Button {
                            objectName: "jobErrorRunAgain"
                            flat: true
                            font.capitalization: Font.MixedCase
                            text: qsTr("Run Again")
                            onClicked: page.askRun(jobs.openKey)
                        }
                    }
                }
            }
            GridLayout {
                Layout.fillWidth: true
                columns: 2
                columnSpacing: 16
                rowSpacing: 6
                Label { text: qsTr("Repeats"); color: theme.colors.muted }
                Label { objectName: "jobSchedule"; Layout.fillWidth: true; text: detailScroll.d.schedule || ""; wrapMode: Text.Wrap }
                Label { visible: (detailScroll.d.next || "").length > 0; text: detailScroll.d.nextLabel || ""; color: theme.colors.muted }
                Label { objectName: "jobNext"; visible: (detailScroll.d.next || "").length > 0; Layout.fillWidth: true; text: detailScroll.d.next || "" }
                Label { visible: (detailScroll.d.lastRun || "").length > 0; text: qsTr("Last Run"); color: theme.colors.muted }
                Label { visible: (detailScroll.d.lastRun || "").length > 0; Layout.fillWidth: true; text: detailScroll.d.lastRun || "" }
                Label { visible: (detailScroll.d.model || "").length > 0; text: qsTr("Model"); color: theme.colors.muted }
                Label { visible: (detailScroll.d.model || "").length > 0; Layout.fillWidth: true; text: detailScroll.d.model || "" }
                Label { text: qsTr("Delivers To"); color: theme.colors.muted }
                Label { objectName: "jobDelivers"; Layout.fillWidth: true; text: detailScroll.d.delivers || ""; wrapMode: Text.Wrap }
            }
            Label {
                text: detailScroll.d.promptLabel === "Script" ? qsTr("Script") : qsTr("Prompt")
                font.bold: true
                Layout.topMargin: 6
            }
            TextEdit {
                objectName: "jobPrompt"
                Layout.fillWidth: true
                text: detailScroll.d.prompt || ""
                textFormat: TextEdit.PlainText
                wrapMode: TextEdit.Wrap
                readOnly: true
                selectByMouse: true
                color: theme.foreground
            }
            RowLayout {
                Layout.topMargin: 6
                Label {
                    text: qsTr("Run History · %1").arg(jobs.runs.count)
                    font.bold: true
                }
                Label {
                    Layout.fillWidth: true
                    text: detailScroll.d.runNote || ""
                    color: theme.colors.muted
                    elide: Text.ElideRight
                }
            }
            Label {
                visible: jobs.runs.count === 0
                text: jobs.runsLoading ? qsTr("Loading…") : qsTr("No saved runs yet")
                color: theme.colors.muted
            }
            Repeater {
                model: jobs.runs
                delegate: ItemDelegate {
                    required property int index
                    required property string title
                    required property string detail
                    required property string opens
                    objectName: "jobRun-" + index
                    Layout.fillWidth: true
                    enabled: opens === "chat"
                    topPadding: 10
                    bottomPadding: 10
                    onClicked: jobs.openRun(index)
                    contentItem: ColumnLayout {
                        spacing: 2
                        Label { text: title + (opens === "chat" ? "  ›" : "") }
                        Label { text: detail; color: theme.colors.muted; font.pixelSize: 12; elide: Text.ElideRight; Layout.fillWidth: true }
                    }
                }
            }
            Button {
                objectName: "jobDeleteButton"
                Layout.topMargin: 16
                flat: true
                font.capitalization: Font.MixedCase
                text: qsTr("Delete Job")
                contentItem: Label {
                    text: parent.text
                    color: theme.colors.red
                }
                onClicked: page.askDelete(jobs.openKey)
            }
        }
    }

    // Cron Inbox (Hermes v0.23.6): scheduled job deliveries, unread first, mark read/unread and open a run.
    ColumnLayout {
        id: inboxView
        objectName: "cronInboxView"
        anchors.fill: parent
        visible: jobs.inboxShown
        spacing: 8
        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            Button {
                objectName: "inboxBack"
                flat: true
                font.capitalization: Font.MixedCase
                text: "‹ " + qsTr("Jobs")
                onClicked: jobs.closeInbox()
            }
            Label {
                Layout.fillWidth: true
                text: qsTr("Inbox")
                font.bold: true
                font.pixelSize: 18
            }
            Button {
                objectName: "inboxRefresh"
                flat: true
                font.capitalization: Font.MixedCase
                text: jobs.inboxLoading ? qsTr("Refreshing…") : qsTr("Refresh")
                enabled: !jobs.inboxLoading
                onClicked: jobs.refreshInbox()
            }
        }
        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            Button {
                objectName: "inboxFilter-all"
                flat: true
                checkable: true
                checked: jobs.inboxFilter === "all"
                font.capitalization: Font.MixedCase
                text: qsTr("All")
                onClicked: jobs.inboxFilter = "all"
            }
            Button {
                objectName: "inboxFilter-unread"
                flat: true
                checkable: true
                checked: jobs.inboxFilter === "unread"
                font.capitalization: Font.MixedCase
                text: jobs.inboxUnread > 0 ? qsTr("Unread (%1)").arg(jobs.inboxUnread) : qsTr("Unread")
                onClicked: jobs.inboxFilter = "unread"
            }
            Item { Layout.fillWidth: true }
            Label {
                visible: page.inboxRows.length > 0
                text: qsTr("%n items", "", page.inboxRows.length)
                color: theme.colors.muted
            }
        }
        ColumnLayout {
            Layout.fillWidth: true
            Layout.topMargin: 16
            visible: jobs.inboxError.length > 0 && jobs.inboxItems.length === 0 && !jobs.inboxLoading
            spacing: 6
            Label {
                Layout.fillWidth: true
                horizontalAlignment: Text.AlignHCenter
                font.bold: true
                text: qsTr("Couldn’t Load Inbox")
            }
            Label {
                objectName: "inboxError"
                Layout.fillWidth: true
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                color: theme.colors.muted
                text: jobs.inboxError
            }
            Button {
                objectName: "inboxRetry"
                Layout.alignment: Qt.AlignHCenter
                text: qsTr("Try Again")
                onClicked: jobs.refreshInbox()
            }
        }
        ColumnLayout {
            Layout.fillWidth: true
            Layout.topMargin: 24
            visible: jobs.inboxItems.length === 0 && jobs.inboxError.length === 0 && !jobs.inboxLoading
            spacing: 6
            Label {
                objectName: "inboxEmptyTitle"
                Layout.fillWidth: true
                horizontalAlignment: Text.AlignHCenter
                font.bold: true
                text: jobs.inboxFilter === "unread" ? qsTr("All Caught Up") : qsTr("No Inbox Deliveries Yet")
            }
            Label {
                objectName: "inboxEmptyText"
                Layout.fillWidth: true
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                color: theme.colors.muted
                text: jobs.inboxFilter === "unread"
                      ? qsTr("You have no unread scheduled job deliveries.")
                      : qsTr("Scheduled jobs delivering to Inbox will appear here.")
            }
        }
        ListView {
            id: inboxList
            objectName: "inboxList"
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            model: page.inboxRows
            ScrollBar.vertical: ScrollBar {}
            delegate: ItemDelegate {
                id: inboxRow
                required property var modelData
                objectName: "inboxRow-" + modelData.sessionId
                width: inboxList.width
                topPadding: 10
                bottomPadding: 10
                Accessible.name: modelData.jobName
                                 + (modelData.unread ? qsTr(", unread") : "")
                                 + (modelData.running ? qsTr(", running") : "")
                                 + (modelData.preview.length > 0 ? ", " + modelData.preview : "")
                onClicked: jobs.openInboxItem(modelData.sessionId)
                TapHandler {
                    acceptedButtons: Qt.RightButton
                    onTapped: (point) => inboxMenu.show(inboxRow, inboxRow.modelData, point.position.x, point.position.y)
                }
                contentItem: RowLayout {
                    spacing: 8
                    Rectangle {
                        Layout.alignment: Qt.AlignTop
                        Layout.topMargin: 5
                        width: 8
                        height: 8
                        radius: 4
                        color: theme.accent
                        visible: inboxRow.modelData.unread
                    }
                    Item {
                        visible: !inboxRow.modelData.unread
                        width: 8
                        height: 8
                    }
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 2
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 6
                            Label {
                                Layout.fillWidth: true
                                text: inboxRow.modelData.jobName
                                font.bold: inboxRow.modelData.unread
                                elide: Text.ElideRight
                            }
                            Label {
                                visible: inboxRow.modelData.running
                                text: qsTr("Running")
                                color: theme.colors.muted
                                font.pixelSize: 11
                                font.bold: true
                            }
                            Label {
                                visible: inboxRow.modelData.time.length > 0
                                text: inboxRow.modelData.time
                                color: theme.colors.muted
                                font.pixelSize: 11
                            }
                        }
                        Label {
                            Layout.fillWidth: true
                            visible: inboxRow.modelData.preview.length > 0
                            text: inboxRow.modelData.preview
                            color: theme.colors.muted
                            font.pixelSize: 12
                            wrapMode: Text.Wrap
                            maximumLineCount: 2
                            elide: Text.ElideRight
                        }
                    }
                }
            }
        }
    }
}
