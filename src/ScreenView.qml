// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Lookout

// Bot Screen: the whole computer a bot works on, live, with control taken and given back; or, where the gateway
// has no live screen, the bot's latest screenshots.
Item {
    id: page
    objectName: "screenView"
    readonly property var sc: backend.screen
    readonly property bool live: sc.state === "live" || (sc.state === "attaching" && sc.hasFrame)

    // A stream out of view pauses and comes back by itself.
    readonly property bool onView: visible && Window.window !== null && Window.window.visibility !== Window.Minimized
                                   && Window.window.visibility !== Window.Hidden
    onOnViewChanged: sc.setOnView(onView)

    function showControlSetup() {
        page.sc.openControlSetup()
        controlSetup.open()
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 8

        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            Button {
                objectName: "screenClose"
                flat: true
                focusPolicy: Qt.NoFocus
                font.capitalization: Font.MixedCase
                text: "‹  " + qsTr("Back")
                onClicked: page.sc.close()
            }
            Label {
                objectName: "screenTitle"
                text: page.sc.title
                font.bold: true
                font.pixelSize: 16
            }
            Label {
                objectName: "screenSubtitle"
                Layout.fillWidth: true
                text: page.sc.subtitle
                color: theme.colors.muted
                elide: Text.ElideRight
            }
        }

        // Notes: why control works as it does right now.
        Column {
            Layout.fillWidth: true
            spacing: 4
            visible: page.sc.notes.length > 0 || page.sc.errorText.length > 0
            RowLayout {
                width: parent.width
                visible: page.sc.errorText.length > 0
                Label {
                    objectName: "screenError"
                    Layout.fillWidth: true
                    text: page.sc.errorText
                    color: theme.colors.red
                    wrapMode: Text.Wrap
                }
                Button {
                    objectName: "screenDismiss"
                    flat: true
                    focusPolicy: Qt.NoFocus
                    font.capitalization: Font.MixedCase
                    text: qsTr("Dismiss")
                    onClicked: page.sc.dismissError()
                }
            }
            Repeater {
                model: page.sc.notes
                delegate: Label {
                    required property var modelData
                    required property int index
                    objectName: "screenNote-" + index
                    width: parent.width
                    topPadding: 4
                    bottomPadding: 4
                    text: modelData
                    color: theme.colors.muted
                    wrapMode: Text.Wrap
                }
            }
            Button {
                objectName: "screenEnableControl"
                visible: page.sc.enableControlRow
                flat: true
                focusPolicy: Qt.NoFocus
                font.capitalization: Font.MixedCase
                text: qsTr("Enable Screen Control") + "  ›"
                onClicked: page.showControlSetup()
            }
        }

        // The picture.
        Rectangle {
            Layout.fillWidth: true
            Layout.fillHeight: true
            visible: page.live || page.sc.state === "attaching" || page.sc.state === "connecting"
            color: "black"
            radius: 6
            clip: true
            ScreenStage {
                id: stage
                objectName: "screenStage"
                anchors.fill: parent
                page: page.sc
                opacity: page.sc.state === "live" ? 1 : 0.4
            }
            Column {
                anchors.centerIn: parent
                spacing: 8
                visible: page.sc.state !== "live"
                BusyIndicator {
                    anchors.horizontalCenter: parent.horizontalCenter
                    running: parent.visible
                }
                Label {
                    objectName: "screenConnecting"
                    text: page.sc.body
                    color: "white"
                }
            }
            Label {
                objectName: "screenPill"
                visible: page.sc.pill.length > 0
                anchors.top: parent.top
                anchors.horizontalCenter: parent.horizontalCenter
                anchors.topMargin: 12
                padding: 8
                text: page.sc.pill
                color: "white"
                background: Rectangle { color: "#cc333333"; radius: 12 }
            }
        }

        // A page of words: why there's no live screen, and what to do.
        ScrollView {
            Layout.fillWidth: true
            Layout.fillHeight: true
            visible: !page.live && ["noAnswer", "screenshots", "missing", "off", "stopped"].indexOf(page.sc.state) >= 0
            contentWidth: availableWidth
            ColumnLayout {
                width: parent.width
                spacing: 12
                Label {
                    objectName: "screenHeading"
                    Layout.fillWidth: true
                    text: page.sc.heading
                    font.bold: true
                    font.pixelSize: 18
                    wrapMode: Text.Wrap
                }
                Label {
                    objectName: "screenBody"
                    Layout.fillWidth: true
                    visible: text.length > 0
                    text: page.sc.body
                    color: theme.colors.muted
                    wrapMode: Text.Wrap
                }
                TextArea {
                    objectName: "screenInstall"
                    Layout.fillWidth: true
                    visible: page.sc.state === "missing" && page.sc.installCommand.length > 0
                    readOnly: true
                    selectByMouse: true
                    wrapMode: TextEdit.Wrap
                    font.family: "monospace"
                    text: page.sc.installCommand
                }
                Label {
                    objectName: "screenFootnote"
                    Layout.fillWidth: true
                    visible: text.length > 0
                    text: page.sc.footnote
                    color: theme.colors.muted
                    font.pixelSize: 12
                    wrapMode: Text.Wrap
                }
                Row {
                    spacing: 8
                    Button {
                        objectName: "screenRetry"
                        visible: page.sc.state === "noAnswer"
                        text: qsTr("Try Again")
                        onClicked: page.sc.retry()
                    }
                    Button {
                        objectName: "screenCopy"
                        visible: page.sc.state === "missing" && page.sc.installCommand.length > 0
                        text: qsTr("Copy")
                        onClicked: page.sc.copyInstall()
                    }
                    Button {
                        objectName: "screenCheck"
                        visible: page.sc.state === "missing"
                        text: qsTr("Check Again")
                        onClicked: page.sc.retry()
                    }
                    Button {
                        objectName: "screenStart"
                        visible: page.sc.state === "off"
                        enabled: !page.sc.starting
                        text: page.sc.starting ? qsTr("Starting…") : qsTr("Start Screen")
                        onClicked: page.sc.start()
                    }
                    Button {
                        objectName: "screenReconnect"
                        visible: page.sc.state === "stopped"
                        text: qsTr("Reconnect")
                        onClicked: page.sc.reconnect()
                    }
                }

                // The latest screenshot, as it was taken.
                Rectangle {
                    objectName: "screenShotFrame"
                    Layout.fillWidth: true
                    Layout.preferredHeight: Math.max(220, width * 10 / 16)
                    visible: page.sc.state === "screenshots"
                    color: theme.colors.selection
                    radius: 12
                    clip: true
                    ScreenStage {
                        objectName: "screenShot"
                        anchors.fill: parent
                        anchors.margins: 6
                        page: page.sc
                        shot: true
                        visible: page.sc.hasShot
                    }
                    Label {
                        objectName: "screenShotLine"
                        anchors.centerIn: parent
                        width: parent.width - 32
                        horizontalAlignment: Text.AlignHCenter
                        visible: !page.sc.hasShot || page.sc.shotLine.length > 0
                        text: page.sc.shotLine
                        color: theme.colors.muted
                        wrapMode: Text.Wrap
                    }
                }
                Label {
                    objectName: "screenShotCaption"
                    Layout.fillWidth: true
                    visible: page.sc.state === "screenshots" && text.length > 0
                    text: page.sc.shotCaption
                    color: theme.colors.muted
                    font.pixelSize: 12
                    wrapMode: Text.Wrap
                }
                ScreenSetupCard {
                    objectName: "screenSetupCard"
                    Layout.fillWidth: true
                    visible: page.sc.state === "screenshots"
                    screen: page.sc
                }
            }
        }

        // Who is in control, and taking it or giving it back.
        RowLayout {
            Layout.fillWidth: true
            visible: page.live
            spacing: 8
            Label {
                objectName: "screenControl"
                text: page.sc.controlLine
                color: page.sc.heldBefore ? theme.colors.orange : page.sc.mine ? theme.colors.green : theme.colors.muted
                font.bold: page.sc.mine || page.sc.heldBefore
            }
            Label {
                Layout.fillWidth: true
                visible: page.sc.mine
                text: qsTr("Your pointer and keys go to the screen.")
                color: theme.colors.muted
                elide: Text.ElideRight
            }
            Item { Layout.fillWidth: !page.sc.mine }
            Button {
                objectName: "screenPaste"
                visible: page.sc.mine
                focusPolicy: Qt.NoFocus
                text: qsTr("Paste")
                onClicked: page.sc.paste()
            }
            Button {
                objectName: "screenTake"
                visible: !page.sc.mine && !page.sc.someoneElse
                enabled: page.sc.canTakeControl
                focusPolicy: Qt.NoFocus
                text: page.sc.takeLabel
                onClicked: {
                    page.sc.takeControl()
                    stage.forceActiveFocus()
                }
            }
            Button {
                objectName: "screenGive"
                visible: page.sc.mine || page.sc.heldBefore
                focusPolicy: Qt.NoFocus
                text: qsTr("Give Back")
                onClicked: page.sc.giveBack()
            }
            Button {
                objectName: "screenEndOther"
                visible: page.sc.someoneElse
                focusPolicy: Qt.NoFocus
                text: qsTr("End Their Control")
                onClicked: page.sc.endTheirControl()
            }
        }
    }

    Dialog {
        id: controlSetup
        objectName: "screenControlSetupDialog"
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(560, parent ? parent.width - 48 : 560)
        modal: true
        title: qsTr("Screen Control")
        background: Rectangle { color: theme.background; border.color: theme.colors.selection; radius: theme.radius }
        onClosed: page.sc.closeControlSetup()
        contentItem: ColumnLayout {
            spacing: 10
            ScrollView {
                Layout.fillWidth: true
                Layout.maximumHeight: 420
                contentWidth: availableWidth
                clip: true
                ScreenSetupCard {
                    objectName: "screenControlSetupCard"
                    width: parent.width
                    screen: page.sc
                }
            }
            RowLayout {
                Layout.alignment: Qt.AlignRight
                AccentButton {
                    objectName: "screenControlSetupDone"
                    text: qsTr("Done")
                    onClicked: controlSetup.close()
                }
            }
        }
    }
}
