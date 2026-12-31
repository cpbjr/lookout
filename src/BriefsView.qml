// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Briefs (the Windows HQ's Briefs page): what every scheduled job reported, grouped by job, newest first. Runs in a
// row that say much the same thing fold into one line; a job's count is the runs you haven't opened.
Item {
    id: page
    objectName: "briefsView"
    readonly property var briefs: backend.briefs

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 16
        spacing: 10

        RowLayout {
            Layout.fillWidth: true
            Label {
                Layout.fillWidth: true
                text: qsTr("Briefs")
                font.pixelSize: 20
                font.bold: true
            }
            BusyIndicator {
                running: page.briefs.loading
                visible: running
                implicitWidth: 22
                implicitHeight: 22
            }
            Button {
                objectName: "briefsMarkAllRead"
                visible: page.briefs.unread > 0
                flat: true
                text: qsTr("Mark All Read")
                onClicked: page.briefs.markAllRead()
            }
            Button {
                objectName: "briefsRefresh"
                flat: true
                text: qsTr("Refresh")
                enabled: !page.briefs.loading
                onClicked: page.briefs.refresh()
            }
        }

        ColumnLayout {
            Layout.fillWidth: true
            Layout.topMargin: 40
            visible: page.briefs.groups.length === 0
            spacing: 6
            Label {
                Layout.alignment: Qt.AlignHCenter
                font.bold: true
                text: page.briefs.error.length > 0 ? page.briefs.error : page.briefs.loading ? qsTr("Loading Briefs…") : qsTr("No Briefs Yet")
            }
            Label {
                Layout.alignment: Qt.AlignHCenter
                Layout.maximumWidth: 420
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                color: theme.colors.muted
                text: page.briefs.loading ? qsTr("Reading your scheduled jobs’ latest runs.")
                                          : qsTr("What your scheduled jobs report shows here, grouped by job.")
            }
        }

        ScrollView {
            Layout.fillWidth: true
            Layout.fillHeight: true
            visible: page.briefs.groups.length > 0
            contentWidth: availableWidth
            ColumnLayout {
                width: parent.width
                spacing: 12
                Repeater {
                    model: page.briefs.groups
                    delegate: ColumnLayout {
                        id: group
                        required property var modelData
                        required property int index
                        Layout.fillWidth: true
                        spacing: 6
                        ItemDelegate {
                            objectName: "briefJob-" + group.index
                            Layout.fillWidth: true
                            onClicked: {
                                page.briefs.toggleJob(group.modelData.job)
                                if (!group.modelData.collapsed)
                                    return
                                page.briefs.markJobRead(group.modelData.job)
                            }
                            contentItem: RowLayout {
                                spacing: 8
                                Label {
                                    text: group.modelData.collapsed ? "▸" : "▾"
                                    color: theme.colors.muted
                                }
                                Label {
                                    Layout.fillWidth: true
                                    font.bold: true
                                    elide: Text.ElideRight
                                    text: group.modelData.job
                                }
                                Rectangle {
                                    visible: group.modelData.unread > 0
                                    radius: height / 2
                                    color: theme.accent
                                    implicitHeight: 18
                                    implicitWidth: Math.max(18, count.implicitWidth + 10)
                                    Label {
                                        id: count
                                        anchors.centerIn: parent
                                        color: theme.background
                                        font.pixelSize: 11
                                        text: group.modelData.unread
                                    }
                                }
                                Label {
                                    color: theme.colors.muted
                                    text: group.modelData.when
                                }
                            }
                        }
                        Repeater {
                            model: group.modelData.collapsed ? [] : group.modelData.rows
                            delegate: ColumnLayout {
                                id: briefRow
                                required property var modelData
                                required property int index
                                Layout.fillWidth: true
                                Layout.leftMargin: 18
                                spacing: 6
                                ItemDelegate {
                                    visible: briefRow.modelData.digest
                                    objectName: "briefDigest-" + group.index + "-" + briefRow.index
                                    Layout.fillWidth: true
                                    text: (briefRow.modelData.open ? "▾  " : "▸  ") + (briefRow.modelData.summary || "")
                                    onClicked: page.briefs.toggleDigest(briefRow.modelData.key)
                                }
                                Repeater {
                                    model: briefRow.modelData.digest ? (briefRow.modelData.open ? briefRow.modelData.entries : [])
                                                                     : [briefRow.modelData.entry]
                                    delegate: Rectangle {
                                        id: brief
                                        required property var modelData
                                        required property int index
                                        objectName: "brief-" + group.index + "-" + briefRow.index + "-" + index
                                        Layout.fillWidth: true
                                        implicitHeight: briefColumn.implicitHeight + 20
                                        radius: theme.radius
                                        color: theme.colors.selection
                                        border.color: modelData.unread ? theme.accent : "transparent"
                                        ColumnLayout {
                                            id: briefColumn
                                            anchors.fill: parent
                                            anchors.margins: 10
                                            spacing: 4
                                            RowLayout {
                                                Layout.fillWidth: true
                                                Label {
                                                    Layout.fillWidth: true
                                                    color: theme.colors.muted
                                                    text: brief.modelData.when
                                                }
                                                Button {
                                                    objectName: brief.objectName + "-open"
                                                    flat: true
                                                    text: qsTr("Open Chat")
                                                    onClicked: page.briefs.openRun(brief.modelData.id)
                                                }
                                            }
                                            TextEdit {
                                                id: briefText
                                                Layout.fillWidth: true
                                                readOnly: true
                                                selectByMouse: true
                                                wrapMode: TextEdit.Wrap
                                                textFormat: TextEdit.MarkdownText
                                                color: theme.foreground
                                                text: brief.modelData.body
                                                onTextChanged: Qt.callLater(() => { if (typeof theme !== "undefined") theme.styleReply(briefText.textDocument) })
                                                Component.onCompleted: theme.styleReply(briefText.textDocument)
                                                TapHandler {
                                                    onTapped: page.briefs.markRead(brief.modelData.id)
                                                }
                                            }
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}
