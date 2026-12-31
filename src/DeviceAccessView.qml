// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Settings › Device Access (HQ's): what your bots may use from this computer. Every switch starts off; the drafts a
// bot wrote and the alarms it set wait here.
ScrollView {
    id: page
    objectName: "deviceAccessView"
    readonly property var access: backend.deviceAccess
    contentWidth: availableWidth

    ColumnLayout {
        width: page.availableWidth
        spacing: 12

        Label {
            Layout.fillWidth: true
            Layout.margins: 16
            Layout.bottomMargin: 0
            wrapMode: Text.Wrap
            color: theme.colors.muted
            text: page.access.supported
                  ? qsTr("Your bots can use what you switch on here, while Lookout runs. Every request shows under Recent Requests.")
                  : qsTr("This gateway’s HQ add-on doesn’t take Device Access. Update the add-on to share from this computer.")
        }

        Repeater {
            model: page.access.kinds
            delegate: ColumnLayout {
                id: kind
                required property var modelData
                Layout.fillWidth: true
                Layout.leftMargin: 16
                Layout.rightMargin: 16
                spacing: 4
                enabled: page.access.supported
                Label {
                    font.bold: true
                    text: kind.modelData.title
                }
                Label {
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    color: theme.colors.muted
                    text: kind.modelData.about
                }
                Repeater {
                    model: kind.modelData.scopes
                    delegate: Switch {
                        required property var modelData
                        objectName: "deviceSwitch-" + kind.modelData.kind + "-" + modelData.key
                        text: modelData.title
                        checked: modelData.on
                        onToggled: page.access.setSwitch(kind.modelData.kind, modelData.key, checked)
                    }
                }
            }
        }

        Label {
            Layout.leftMargin: 16
            visible: page.access.drafts.length > 0
            font.bold: true
            text: qsTr("Waiting Drafts")
        }
        Repeater {
            model: page.access.drafts
            delegate: RowLayout {
                required property var modelData
                required property int index
                Layout.fillWidth: true
                Layout.leftMargin: 16
                Layout.rightMargin: 16
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 2
                    Label {
                        Layout.fillWidth: true
                        elide: Text.ElideRight
                        text: modelData.title + " · " + modelData.to
                    }
                    Label {
                        Layout.fillWidth: true
                        elide: Text.ElideRight
                        color: theme.colors.muted
                        text: (modelData.subject.length > 0 ? modelData.subject + " · " : "") + modelData.body
                    }
                }
                Button {
                    objectName: "deviceDraftOpen-" + index
                    text: qsTr("Open in Mail")
                    onClicked: page.access.openDraft(modelData.id)
                }
                Button {
                    objectName: "deviceDraftRemove-" + index
                    flat: true
                    text: qsTr("Delete")
                    onClicked: page.access.removeDraft(modelData.id)
                }
            }
        }

        Label {
            Layout.leftMargin: 16
            visible: page.access.alarms.length > 0
            font.bold: true
            text: qsTr("Alarms & Timers")
        }
        Repeater {
            model: page.access.alarms
            delegate: RowLayout {
                required property var modelData
                required property int index
                Layout.fillWidth: true
                Layout.leftMargin: 16
                Layout.rightMargin: 16
                Label {
                    Layout.fillWidth: true
                    text: modelData.label + " · " + modelData.when
                }
                Button {
                    objectName: "deviceAlarmCancel-" + index
                    flat: true
                    text: qsTr("Cancel")
                    onClicked: page.access.cancelAlarm(modelData.id)
                }
            }
        }

        Label {
            Layout.leftMargin: 16
            visible: page.access.recent.length > 0
            font.bold: true
            text: qsTr("Recent Requests")
        }
        Repeater {
            model: page.access.recent
            delegate: Label {
                required property string modelData
                Layout.leftMargin: 16
                color: theme.colors.muted
                text: modelData
            }
        }
        Item { implicitHeight: 16 }
    }
}
