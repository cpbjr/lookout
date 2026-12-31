// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Lookout 1.0

// Bot Screen (HQ's spec docs/spec/3x-screen.md): watch a bot's computer and take control of it.
Item {
    id: page
    objectName: "screenView"
    readonly property var s: backend.screen

    function showControlSetup() {
        page.s.openControlSetup()
        controlSetup.open()
    }

    Connections {
        target: page.s
        function onChanged() {
            if (page.s.holding && page.s.phase === "live" && !controlSetup.visible)
                canvas.forceActiveFocus()
        }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 6

        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: 8
            Layout.rightMargin: 12
            Layout.topMargin: 6
            spacing: 8
            Button {
                objectName: "screenBack"
                flat: true
                focusPolicy: Qt.NoFocus
                font.capitalization: Font.MixedCase
                text: "‹  " + qsTr("Back")
                onClicked: backend.closeScreen()
            }
            ColumnLayout {
                spacing: 0
                Label {
                    objectName: "screenTitle"
                    text: qsTr("%1’s Screen").arg(page.s.botName)
                    font.bold: true
                    font.pixelSize: 16
                }
                Label {
                    objectName: "screenSubtitle"
                    visible: text.length > 0
                    text: page.s.screenLabel
                    color: theme.colors.muted
                    font.pixelSize: 11
                }
            }
            Item { Layout.fillWidth: true }
        }

        // Notes under the title bar (spec §5.9), plus the failed call's line.
        ColumnLayout {
            Layout.fillWidth: true
            Layout.leftMargin: 12
            Layout.rightMargin: 12
            spacing: 4
            visible: page.s.errorLine.length > 0 || page.s.notes.length > 0 || page.s.enableControlRow
            RowLayout {
                Layout.fillWidth: true
                visible: page.s.errorLine.length > 0
                spacing: 8
                Label {
                    objectName: "screenErrorLine"
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    color: theme.colors.red
                    text: page.s.errorLine
                }
                Button {
                    objectName: "screenErrorDismiss"
                    flat: true
                    focusPolicy: Qt.NoFocus
                    font.capitalization: Font.MixedCase
                    text: qsTr("Dismiss")
                    onClicked: page.s.dismissError()
                }
            }
            Repeater {
                model: page.s.notes
                delegate: Label {
                    required property var modelData
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    color: modelData.warning ? theme.colors.orange : theme.colors.muted
                    text: (modelData.warning ? "⚠  " : "") + modelData.text
                }
            }
            Button {
                objectName: "screenEnableControl"
                visible: page.s.enableControlRow
                flat: true
                focusPolicy: Qt.NoFocus
                font.capitalization: Font.MixedCase
                text: qsTr("Enable Screen Control") + "  ›"
                onClicked: page.showControlSetup()
            }
        }

        Rectangle {
            id: stage
            objectName: "screenStage"
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.leftMargin: 12
            Layout.rightMargin: 12
            radius: theme.radius
            color: "#000000"
            clip: true

            ScreenCanvas {
                id: canvas
                objectName: "screenCanvas"
                anchors.fill: parent
                anchors.margins: 4
                visible: page.s.hasFrame && (page.s.phase === "live" || page.s.phase === "attaching")
                opacity: page.s.phase === "attaching" ? 0.4 : 1
                page: page.s
                interactive: page.s.phase === "live" && page.s.holding
                focus: page.s.phase === "live" && page.s.holding
            }

            Label {
                objectName: "screenAttaching"
                anchors.horizontalCenter: parent.horizontalCenter
                anchors.bottom: parent.bottom
                anchors.bottomMargin: 16
                visible: page.s.phase === "attaching" && page.s.hasFrame
                wrapMode: Text.Wrap
                color: "#e6e6e6"
                text: qsTr("Connecting to the screen…")
            }

            // The fallback: the bot's latest screenshot while the gateway has no live screen (spec §5.14).
            ScrollView {
                id: fallbackScroll
                objectName: "screenshotsView"
                anchors.fill: parent
                visible: page.s.phase === "fallback"
                contentWidth: fallbackScroll.availableWidth
                clip: true
                ScrollBar.vertical.policy: ScrollBar.AsNeeded
                ColumnLayout {
                    width: Math.min(Math.max(240, fallbackScroll.availableWidth - 32), 760)
                    x: Math.max(16, (fallbackScroll.availableWidth - width) / 2)
                    spacing: 10
                    Item { Layout.preferredHeight: 4 }
                    Label {
                        objectName: "screenshotsHeading"
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        font.bold: true
                        font.pixelSize: 20
                        color: theme.foreground
                        text: page.s.fallbackHeading
                    }
                    Label {
                        objectName: "screenshotsDetail"
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        color: theme.colors.muted
                        text: page.s.fallbackDetail
                    }
                    Rectangle {
                        objectName: "screenshotsFrame"
                        Layout.fillWidth: true
                        Layout.preferredHeight: Math.round(width * 0.625)
                        radius: 12
                        color: "#16181e"
                        clip: true
                        Image {
                            objectName: "screenshotsPicture"
                            anchors.fill: parent
                            anchors.margins: 6
                            fillMode: Image.PreserveAspectFit
                            cache: false
                            asynchronous: false
                            visible: page.s.fallbackShowsPicture
                            source: page.s.fallbackShowsPicture ? page.s.fallbackPictureSource : ""
                        }
                        ColumnLayout {
                            anchors.centerIn: parent
                            width: parent.width - 32
                            spacing: 8
                            visible: !page.s.fallbackShowsPicture
                            BusyIndicator {
                                Layout.alignment: Qt.AlignHCenter
                                running: page.s.fallbackWaiting
                                visible: page.s.fallbackWaiting
                            }
                            Label {
                                objectName: "screenshotsStatus"
                                Layout.fillWidth: true
                                horizontalAlignment: Text.AlignHCenter
                                wrapMode: Text.Wrap
                                color: "#b8b8b8"
                                text: page.s.fallbackEmpty
                            }
                        }
                    }
                    Label {
                        objectName: "screenshotsCaption"
                        Layout.fillWidth: true
                        visible: text.length > 0
                        wrapMode: Text.Wrap
                        color: theme.colors.muted
                        font.pixelSize: 12
                        text: page.s.fallbackCaption
                    }
                    ScreenSetupCard {
                        objectName: "screenshotsSetupCard"
                        Layout.fillWidth: true
                        screen: page.s
                    }
                    Item { Layout.preferredHeight: 6 }
                }
            }

            // S0, S1, S3, S4 and S7 cards.
            ColumnLayout {
                objectName: "screenStateCard"
                anchors.centerIn: parent
                width: Math.min(parent.width - 48, 540)
                spacing: 12
                visible: page.s.phase === "connecting" || page.s.phase === "no-answer"
                         || page.s.phase === "missing" || page.s.phase === "off" || page.s.phase === "ended"
                BusyIndicator {
                    Layout.alignment: Qt.AlignHCenter
                    running: page.s.phase === "connecting"
                    visible: page.s.phase === "connecting"
                }
                Label {
                    objectName: "screenStateTitle"
                    Layout.fillWidth: true
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.Wrap
                    color: "#e6e6e6"
                    font.pixelSize: 18
                    font.bold: true
                    visible: text.length > 0
                    text: {
                        switch (page.s.phase) {
                        case "no-answer": return qsTr("Couldn’t Reach %1’s Screen").arg(page.s.botName)
                        case "missing": return qsTr("Screen Add-on Missing")
                        case "off": return qsTr("Screen Is Off")
                        case "ended": return page.s.stateTitle
                        default: return ""
                        }
                    }
                }
                Label {
                    objectName: "screenStateBody"
                    Layout.fillWidth: true
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.Wrap
                    color: "#b8b8b8"
                    visible: text.length > 0
                    text: {
                        switch (page.s.phase) {
                        case "connecting": return qsTr("Connecting to the screen…")
                        case "no-answer": return page.s.failureText
                        case "missing": return qsTr("The computer that runs Hermes needs a desktop add-on before %1 can have a screen. Whoever looks after it can run this there:").arg(page.s.botName)
                        case "off": return qsTr("Start this bot’s desktop to watch what it does and take over when it needs you.")
                        case "ended": return page.s.stateDetail
                        default: return ""
                        }
                    }
                }
                Rectangle {
                    objectName: "screenInstallBox"
                    Layout.fillWidth: true
                    visible: page.s.phase === "missing" && page.s.installCommand.length > 0
                    radius: 8
                    color: "#1a1c22"
                    border.color: "#2c2f38"
                    implicitHeight: installText.implicitHeight + 16
                    TextArea {
                        id: installText
                        objectName: "screenInstallCommand"
                        anchors.fill: parent
                        anchors.margins: 8
                        readOnly: true
                        selectByMouse: true
                        wrapMode: TextEdit.WrapAnywhere
                        color: "#e6e6e6"
                        background: null
                        font.family: "monospace"
                        text: page.s.installCommand
                    }
                }
                Label {
                    objectName: "screenPlacement"
                    Layout.fillWidth: true
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.Wrap
                    color: "#b8b8b8"
                    visible: page.s.phase === "off" && page.s.placement.startsWith("terminal:")
                    text: qsTr("Screen runs inside the %1 sandbox, with the terminal.").arg(page.s.placement.substring(9))
                }
                RowLayout {
                    Layout.alignment: Qt.AlignHCenter
                    spacing: 10
                    Button {
                        objectName: "screenCopyInstall"
                        visible: page.s.phase === "missing" && page.s.installCommand.length > 0
                        flat: true
                        focusPolicy: Qt.NoFocus
                        font.capitalization: Font.MixedCase
                        text: qsTr("Copy")
                        onClicked: page.s.copyInstallCommand()
                    }
                    AccentButton {
                        objectName: "screenStatePrimary"
                        visible: text.length > 0
                        enabled: page.s.phase !== "off" || !page.s.busyStart
                        text: {
                            switch (page.s.phase) {
                            case "no-answer": return qsTr("Try Again")
                            case "missing": return qsTr("Check Again")
                            case "off": return page.s.busyStart ? qsTr("Starting…") : qsTr("Start Screen")
                            case "ended": return qsTr("Reconnect")
                            default: return ""
                            }
                        }
                        onClicked: {
                            if (page.s.phase === "no-answer")
                                page.s.retry()
                            else if (page.s.phase === "missing")
                                page.s.checkAgain()
                            else if (page.s.phase === "off")
                                page.s.startScreen()
                            else if (page.s.phase === "ended")
                                page.s.reconnect()
                        }
                    }
                }
            }

            Label {
                objectName: "screenConnectingOverlay"
                anchors.centerIn: parent
                visible: page.s.phase === "attaching" && !page.s.hasFrame
                color: "#e6e6e6"
                text: qsTr("Connecting to the screen…")
            }

            Label {
                objectName: "screenNotice"
                anchors.horizontalCenter: parent.horizontalCenter
                anchors.bottom: parent.bottom
                anchors.bottomMargin: 12
                visible: page.s.notice.length > 0
                wrapMode: Text.Wrap
                horizontalAlignment: Text.AlignHCenter
                color: "#f7b955"
                text: page.s.notice
            }
        }

        // Who is in control, Take Control / Give Back / End Their Control, and the key bar (spec §5.5, §5.6).
        ColumnLayout {
            objectName: "screenBar"
            Layout.fillWidth: true
            Layout.leftMargin: 12
            Layout.rightMargin: 12
            Layout.bottomMargin: 8
            spacing: 6
            visible: page.s.phase === "live"
            RowLayout {
                Layout.fillWidth: true
                spacing: 8
                Label {
                    objectName: "screenCaption"
                    Layout.fillWidth: true
                    elide: Text.ElideRight
                    font.bold: true
                    color: page.s.heldBefore ? theme.colors.orange : theme.foreground
                    text: page.s.caption
                }
                Button {
                    objectName: "screenTake"
                    visible: !page.s.holding
                    flat: false
                    focusPolicy: Qt.NoFocus
                    font.capitalization: Font.MixedCase
                    enabled: page.s.canTake && !page.s.busyTake && !page.s.busyGive && !page.s.busyForce
                    text: page.s.heldBefore ? qsTr("Resume Control") : qsTr("Take Control")
                    onClicked: page.s.takeControl()
                }
                Button {
                    objectName: "screenGive"
                    visible: page.s.holding || page.s.heldBefore
                    flat: true
                    focusPolicy: Qt.NoFocus
                    font.capitalization: Font.MixedCase
                    enabled: !page.s.busyGive && !page.s.busyTake
                    text: qsTr("Give Back")
                    onClicked: page.s.giveBack()
                }
                Button {
                    objectName: "screenForce"
                    visible: page.s.otherHolds
                    flat: true
                    focusPolicy: Qt.NoFocus
                    font.capitalization: Font.MixedCase
                    enabled: !page.s.busyForce && !page.s.busyTake
                    text: qsTr("End Their Control")
                    onClicked: page.s.forceHandBack()
                }
            }
            RowLayout {
                Layout.fillWidth: true
                visible: page.s.holding
                spacing: 4
                Button {
                    objectName: "screenKeyEsc"
                    flat: true
                    focusPolicy: Qt.NoFocus
                    text: "Esc"
                    Accessible.name: qsTr("Escape")
                    onClicked: page.s.sendNamed("escape")
                }
                Button {
                    objectName: "screenKeyTab"
                    flat: true
                    focusPolicy: Qt.NoFocus
                    text: "Tab"
                    Accessible.name: qsTr("Tab")
                    onClicked: page.s.sendNamed("tab")
                }
                Button {
                    objectName: "screenKeyLeft"
                    flat: true
                    focusPolicy: Qt.NoFocus
                    text: "←"
                    Accessible.name: qsTr("Left arrow")
                    onClicked: page.s.sendNamed("left")
                }
                Button {
                    objectName: "screenKeyUp"
                    flat: true
                    focusPolicy: Qt.NoFocus
                    text: "↑"
                    Accessible.name: qsTr("Up arrow")
                    onClicked: page.s.sendNamed("up")
                }
                Button {
                    objectName: "screenKeyDown"
                    flat: true
                    focusPolicy: Qt.NoFocus
                    text: "↓"
                    Accessible.name: qsTr("Down arrow")
                    onClicked: page.s.sendNamed("down")
                }
                Button {
                    objectName: "screenKeyRight"
                    flat: true
                    focusPolicy: Qt.NoFocus
                    text: "→"
                    Accessible.name: qsTr("Right arrow")
                    onClicked: page.s.sendNamed("right")
                }
                Item { Layout.fillWidth: true }
                Button {
                    objectName: "screenModCtrl"
                    flat: true
                    focusPolicy: Qt.NoFocus
                    highlighted: page.s.ctrlArmed
                    text: "Ctrl"
                    Accessible.name: qsTr("Control")
                    onClicked: page.s.toggleModifier("ctrl")
                }
                Button {
                    objectName: "screenModAlt"
                    visible: page.s.isMac
                    flat: true
                    focusPolicy: Qt.NoFocus
                    highlighted: page.s.altArmed
                    text: "⌥"
                    Accessible.name: qsTr("Option")
                    onClicked: page.s.toggleModifier("alt")
                }
                Button {
                    objectName: "screenModMeta"
                    visible: page.s.isMac
                    flat: true
                    focusPolicy: Qt.NoFocus
                    highlighted: page.s.metaArmed
                    text: "⌘"
                    Accessible.name: qsTr("Command")
                    onClicked: page.s.toggleModifier("meta")
                }
                Button {
                    objectName: "screenPaste"
                    flat: true
                    focusPolicy: Qt.NoFocus
                    font.capitalization: Font.MixedCase
                    text: qsTr("Paste")
                    onClicked: page.s.paste()
                }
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
        onClosed: page.s.closeControlSetup()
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
                    screen: page.s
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
