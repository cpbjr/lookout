// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Watch Browser: a bot's live browser from the gateway's browser plugin, and taking control of it.
Item {
    id: page
    objectName: "browserWatchView"
    readonly property var bw: backend.browserWatch

    ColumnLayout {
        anchors.fill: parent
        spacing: 8

        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            Button {
                objectName: "watchBack"
                flat: true
                focusPolicy: Qt.NoFocus
                font.capitalization: Font.MixedCase
                text: "‹  " + qsTr("Back")
                onClicked: backend.closeBrowserWatch()
            }
            Label {
                objectName: "watchBotName"
                text: page.bw.botName
                font.bold: true
                font.pixelSize: 16
            }
            Label {
                objectName: "watchStatus"
                Layout.fillWidth: true
                text: page.bw.statusText
                color: page.bw.ask.length > 0 ? theme.colors.orange : theme.colors.muted
                elide: Text.ElideRight
            }
            Button {
                objectName: "watchRetry"
                visible: page.bw.link === "ended" || page.bw.link === "missing" || page.bw.link === "reconnecting"
                flat: true
                focusPolicy: Qt.NoFocus
                font.capitalization: Font.MixedCase
                text: qsTr("Try Again")
                onClicked: page.bw.retry()
            }
            Button {
                objectName: "watchFollow"
                visible: page.bw.link === "live" && !page.bw.mine
                flat: true
                focusPolicy: Qt.NoFocus
                font.capitalization: Font.MixedCase
                text: qsTr("Follow")
                onClicked: page.bw.followBot()
            }
            Button {
                objectName: "watchTake"
                visible: page.bw.link === "live" && !page.bw.mine
                text: qsTr("Take Control")
                onClicked: page.bw.takeControl()
            }
            Button {
                objectName: "watchGive"
                visible: page.bw.link === "live" && (page.bw.mine || page.bw.waiting)
                text: qsTr("Give Back")
                onClicked: page.bw.giveBack()
            }
        }

        Label {
            objectName: "watchNotice"
            Layout.fillWidth: true
            visible: page.bw.notice.length > 0
            text: page.bw.notice
            color: theme.colors.orange
            wrapMode: Text.Wrap
        }

        RowLayout {
            objectName: "watchTabs"
            Layout.fillWidth: true
            visible: page.bw.tabs.length > 0
            spacing: 4
            Repeater {
                model: page.bw.tabs
                delegate: Button {
                    required property var modelData
                    required property int index
                    objectName: "watchTab-" + index
                    flat: true
                    focusPolicy: Qt.NoFocus
                    font.capitalization: Font.MixedCase
                    highlighted: modelData.current
                    text: modelData.title.length > 0 ? modelData.title : modelData.url.length > 0 ? modelData.url : qsTr("Tab")
                    onClicked: page.bw.selectTab(modelData.id)
                }
            }
        }

        RowLayout {
            objectName: "watchNav"
            Layout.fillWidth: true
            visible: page.bw.link === "live"
            spacing: 4
            Button {
                objectName: "watchNavBack"
                flat: true
                focusPolicy: Qt.NoFocus
                text: "‹"
                Accessible.name: qsTr("Back")
                onClicked: page.bw.nav("back")
            }
            Button {
                objectName: "watchNavForward"
                flat: true
                focusPolicy: Qt.NoFocus
                text: "›"
                Accessible.name: qsTr("Forward")
                onClicked: page.bw.nav("forward")
            }
            Button {
                objectName: "watchReload"
                flat: true
                focusPolicy: Qt.NoFocus
                text: "⟳"
                Accessible.name: qsTr("Reload")
                onClicked: page.bw.nav("reload")
            }
            TextField {
                id: address
                objectName: "watchAddress"
                Layout.fillWidth: true
                text: page.bw.url
                placeholderText: qsTr("Address or search")
                onAccepted: {
                    page.bw.go(text)
                    focus = false
                }
            }
            Button {
                objectName: "watchGo"
                flat: true
                focusPolicy: Qt.NoFocus
                font.capitalization: Font.MixedCase
                text: qsTr("Go")
                onClicked: page.bw.go(address.text)
            }
        }

        Rectangle {
            id: stageArea
            objectName: "watchStage"
            Layout.fillWidth: true
            Layout.fillHeight: true
            radius: theme.radius
            color: "#12141a"
            clip: true
            onWidthChanged: if (width > 0 && height > 0) page.bw.setViewSize(Math.round(width), Math.round(height), 1)
            onHeightChanged: if (width > 0 && height > 0) page.bw.setViewSize(Math.round(width), Math.round(height), 1)
            Component.onCompleted: if (width > 0 && height > 0) page.bw.setViewSize(Math.round(width), Math.round(height), 1)

            Image {
                id: frame
                objectName: "watchFrame"
                anchors.fill: parent
                anchors.margins: 4
                fillMode: Image.PreserveAspectFit
                cache: false
                asynchronous: false
                visible: page.bw.hasFrame
                source: page.bw.frameSource
            }

            Item {
                id: stageInput
                objectName: "watchStageInput"
                anchors.fill: parent
                enabled: page.bw.mine
                visible: page.bw.mine
                readonly property real shownWidth: frame.paintedWidth > 0 ? frame.paintedWidth : width
                readonly property real shownHeight: frame.paintedHeight > 0 ? frame.paintedHeight : height
                readonly property real shownLeft: frame.x + (frame.width - shownWidth) / 2
                readonly property real shownTop: frame.y + (frame.height - shownHeight) / 2
                function normX(x) { return (x - shownLeft) / Math.max(1, shownWidth) }
                function normY(y) { return (y - shownTop) / Math.max(1, shownHeight) }
                MouseArea {
                    anchors.fill: parent
                    acceptedButtons: Qt.LeftButton
                    hoverEnabled: true
                    onPressed: (mouse) => page.bw.pointer("down", stageInput.normX(mouse.x), stageInput.normY(mouse.y))
                    onReleased: (mouse) => page.bw.pointer("up", stageInput.normX(mouse.x), stageInput.normY(mouse.y))
                    onPositionChanged: (mouse) => {
                        if (pressed)
                            page.bw.pointer("move", stageInput.normX(mouse.x), stageInput.normY(mouse.y))
                    }
                    onWheel: (wheel) => page.bw.scroll(stageInput.normX(wheel.x), stageInput.normY(wheel.y),
                                                       Math.round(wheel.angleDelta.x / 2), Math.round(wheel.angleDelta.y / 2))
                }
            }

            ColumnLayout {
                anchors.centerIn: parent
                width: Math.min(parent.width - 48, 520)
                spacing: 10
                visible: !page.bw.hasFrame
                Label {
                    objectName: "watchEmptyStatus"
                    Layout.fillWidth: true
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.Wrap
                    color: theme.foreground
                    text: page.bw.statusText
                }
            }
        }

        TextField {
            objectName: "watchType"
            Layout.fillWidth: true
            visible: page.bw.link === "live" && page.bw.mine
            placeholderText: qsTr("Type into the page…")
            onAccepted: {
                page.bw.text(text)
                text = ""
            }
        }
    }
}
