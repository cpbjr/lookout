// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Lookout 1.0

// Terminal (HQ's spec docs/spec/terminal.md): a shell on the gateway's computer, through the Hermes HQ add-on,
// with up to eight tabs, copy and paste, and the add-on's cards.
Item {
    id: page
    objectName: "terminalView"
    readonly property var term: backend.terminal
    readonly property string computer: term.computerName.length > 0 ? term.computerName : qsTr("This Computer")

    function closeTabAt(index) {
        if (index < 0 || index >= page.term.tabCount)
            return
        const tab = page.term.tabs[index]
        if (tab && tab.running)
            closeDialog.ask(index)
        else
            page.term.closeTab(index)
    }

    Connections {
        target: page.term
        function onChanged() {
            if (page.term.pasteAskLines > 0 && !pasteDialog.visible)
                pasteDialog.open()
            else if (page.term.pasteAskLines === 0 && pasteDialog.visible)
                pasteDialog.close()
        }
    }

    Dialog {
        id: pasteDialog
        objectName: "terminalPasteAsk"
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: 440
        modal: true
        title: page.term.pasteAskLines === 1 ? qsTr("Paste and Run?")
                                             : qsTr("Paste %1 Lines?").arg(page.term.pasteAskLines)
        background: Rectangle { color: theme.background; border.color: theme.colors.selection; radius: theme.radius }
        contentItem: ColumnLayout {
            spacing: 10
            Label {
                Layout.preferredWidth: 360
                wrapMode: Text.Wrap
                text: qsTr("Each line runs as soon as it’s pasted, as if you typed it and pressed Return.")
            }
            RowLayout {
                Layout.alignment: Qt.AlignRight
                Button {
                    objectName: "terminalPasteCancel"
                    flat: true
                    font.capitalization: Font.MixedCase
                    text: qsTr("Cancel")
                    onClicked: page.term.cancelPaste()
                }
                AccentButton {
                    objectName: "terminalPasteConfirm"
                    text: qsTr("Paste")
                    onClicked: page.term.confirmPaste()
                }
            }
        }
    }

    Dialog {
        id: closeDialog
        objectName: "terminalCloseAsk"
        property int index: -1
        function ask(at) {
            index = at
            open()
        }
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: 440
        modal: true
        title: qsTr("Close This Tab?")
        background: Rectangle { color: theme.background; border.color: theme.colors.selection; radius: theme.radius }
        contentItem: ColumnLayout {
            spacing: 10
            Label {
                Layout.preferredWidth: 340
                wrapMode: Text.Wrap
                text: qsTr("Its shell ends, with anything still running in it.")
            }
            RowLayout {
                Layout.alignment: Qt.AlignRight
                Button {
                    objectName: "terminalCloseCancel"
                    flat: true
                    font.capitalization: Font.MixedCase
                    text: qsTr("Cancel")
                    onClicked: closeDialog.close()
                }
                AccentButton {
                    objectName: "terminalCloseConfirm"
                    text: qsTr("Close Tab")
                    onClicked: {
                        page.term.closeTab(closeDialog.index)
                        closeDialog.close()
                    }
                }
            }
        }
    }

    Dialog {
        id: renameDialog
        objectName: "terminalRenameDialog"
        property int index: -1
        function ask(at, current) {
            index = at
            renameName.text = current || ""
            open()
        }
        onOpened: renameName.forceActiveFocus()
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: 440
        modal: true
        title: qsTr("Rename Tab")
        background: Rectangle { color: theme.background; border.color: theme.colors.selection; radius: theme.radius }
        contentItem: ColumnLayout {
            spacing: 10
            Label {
                Layout.preferredWidth: 340
                wrapMode: Text.Wrap
                color: theme.colors.muted
                text: qsTr("Leave it empty to name it after what runs in it.")
            }
            TextField {
                id: renameName
                objectName: "terminalRenameName"
                Layout.fillWidth: true
                selectByMouse: true
                onAccepted: {
                    page.term.renameTab(renameDialog.index, renameName.text)
                    renameDialog.close()
                }
            }
            RowLayout {
                Layout.alignment: Qt.AlignRight
                Button {
                    flat: true
                    font.capitalization: Font.MixedCase
                    text: qsTr("Cancel")
                    onClicked: renameDialog.close()
                }
                AccentButton {
                    id: renameSave
                    objectName: "terminalRenameSave"
                    text: qsTr("Rename")
                    onClicked: {
                        page.term.renameTab(renameDialog.index, renameName.text)
                        renameDialog.close()
                    }
                }
            }
        }
    }

    Dialog {
        id: selectTextDialog
        objectName: "terminalSelectDialog"
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        width: Math.min(620, parent.width - 48)
        height: Math.min(520, parent.height - 48)
        title: qsTr("Select Text")
        background: Rectangle { color: theme.background; border.color: theme.colors.selection; radius: theme.radius }
        contentItem: ColumnLayout {
            spacing: 8
            ScrollView {
                Layout.fillWidth: true
                Layout.fillHeight: true
                TextArea {
                    id: selectText
                    objectName: "terminalSelectText"
                    readOnly: true
                    selectByMouse: true
                    wrapMode: TextEdit.NoWrap
                    font: win.monoFont
                }
            }
            RowLayout {
                Layout.alignment: Qt.AlignRight
                Button {
                    objectName: "terminalSelectCopy"
                    flat: true
                    font.capitalization: Font.MixedCase
                    text: qsTr("Copy")
                    onClicked: {
                        if (selectText.selectedText.length > 0) {
                            selectText.copy()
                        } else {
                            selectText.selectAll()
                            selectText.copy()
                            selectText.deselect()
                        }
                    }
                }
                AccentButton {
                    objectName: "terminalSelectClose"
                    text: qsTr("Close")
                    onClicked: selectTextDialog.close()
                }
            }
        }
    }

    Menu {
        id: tabMenu
        objectName: "terminalTabMenu"
        property int index: -1
        MenuItem {
            objectName: "terminalTabRename"
            text: qsTr("Rename…")
            onTriggered: renameDialog.ask(tabMenu.index, page.term.tabs[tabMenu.index] ? page.term.tabs[tabMenu.index].title : "")
        }
        MenuItem {
            objectName: "terminalTabMoveLeft"
            text: qsTr("Move Left")
            enabled: tabMenu.index > 0
            onTriggered: page.term.moveTab(tabMenu.index, tabMenu.index - 1)
        }
        MenuItem {
            objectName: "terminalTabMoveRight"
            text: qsTr("Move Right")
            enabled: tabMenu.index >= 0 && tabMenu.index < page.term.tabCount - 1
            onTriggered: page.term.moveTab(tabMenu.index, tabMenu.index + 1)
        }
        MenuItem {
            objectName: "terminalTabClose"
            text: qsTr("Close Tab")
            enabled: page.term.tabCount > 1
            onTriggered: page.closeTabAt(tabMenu.index)
        }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 6

        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: 8
            Layout.rightMargin: 16
            Layout.topMargin: 8
            spacing: 6
            Button {
                objectName: "terminalBack"
                flat: true
                focusPolicy: Qt.NoFocus
                font.capitalization: Font.MixedCase
                text: "‹  " + qsTr("Settings")
                onClicked: backend.settings.back()
            }
            Label {
                objectName: "terminalComputer"
                text: page.computer
                color: theme.colors.muted
                elide: Text.ElideRight
            }
            Item { Layout.fillWidth: true }
            Button {
                objectName: "terminalNewTab"
                visible: page.term.stage === "terminal"
                enabled: page.term.canAddTab
                flat: true
                focusPolicy: Qt.NoFocus
                font.capitalization: Font.MixedCase
                text: "+  " + qsTr("New Tab")
                onClicked: page.term.newTab()
            }
            Button {
                objectName: "terminalMenuButton"
                visible: page.term.stage === "terminal"
                flat: true
                focusPolicy: Qt.NoFocus
                text: "⋯"
                Accessible.name: qsTr("More")
                onClicked: terminalMenu.popup(terminalMenuButton, 0, terminalMenuButton.height)
            }
        }

        // The tab strip, once there are two tabs.
        RowLayout {
            objectName: "terminalTabs"
            visible: page.term.tabCount > 1 && page.term.stage === "terminal"
            Layout.fillWidth: true
            Layout.leftMargin: 12
            Layout.rightMargin: 16
            spacing: 4
            Repeater {
                model: page.term.tabs
                delegate: RowLayout {
                    required property var modelData
                    required property int index
                    spacing: 0
                    Button {
                        objectName: "terminalTab-" + index
                        flat: true
                        focusPolicy: Qt.NoFocus
                        font.capitalization: Font.MixedCase
                        highlighted: modelData.current
                        text: modelData.title
                        onClicked: page.term.selectTab(index)
                        TapHandler {
                            acceptedButtons: Qt.RightButton
                            onTapped: (point) => {
                                tabMenu.index = index
                                tabMenu.popup()
                            }
                        }
                    }
                    Button {
                        objectName: "terminalTabClose-" + index
                        visible: modelData.current && page.term.tabCount > 1
                        flat: true
                        focusPolicy: Qt.NoFocus
                        text: "✕"
                        Accessible.name: qsTr("Close Tab")
                        onClicked: page.closeTabAt(index)
                    }
                }
            }
        }

        Label {
            objectName: "terminalNotice"
            visible: page.term.notice.length > 0
            Layout.leftMargin: 16
            Layout.rightMargin: 16
            Layout.fillWidth: true
            text: page.term.notice
            color: theme.colors.orange
            wrapMode: Text.Wrap
        }

        Rectangle {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.leftMargin: 12
            Layout.rightMargin: 12
            radius: theme.radius
            color: "#131417"
            clip: true

            TerminalCanvas {
                id: canvas
                objectName: "terminalCanvas"
                anchors.fill: parent
                anchors.margins: 8
                visible: page.term.stage === "terminal"
                page: page.term
                focus: page.term.live
                font: win.monoFont
            }

            // The cards: first-time consent, off, add-on, opening, ended and stopped.
            Rectangle {
                objectName: "terminalCard"
                anchors.fill: parent
                visible: page.term.state !== "live"
                color: "#cc131417"
                ColumnLayout {
                    anchors.centerIn: parent
                    width: Math.min(parent.width - 48, 560)
                    spacing: 12
                    Label {
                        objectName: "terminalCardTitle"
                        Layout.fillWidth: true
                        horizontalAlignment: Text.AlignHCenter
                        wrapMode: Text.Wrap
                        color: "#e6e6e6"
                        font.pixelSize: 18
                        font.bold: true
                        text: {
                            switch (page.term.state) {
                            case "consent": return qsTr("Open a Terminal on %1?").arg(page.computer)
                            case "off": return qsTr("Terminal Is Off")
                            case "checking": return qsTr("Connecting…")
                            case "needs-add-on": return qsTr("Update the Add-on")
                            case "connecting": return qsTr("Opening a shell…")
                            case "reconnecting": return qsTr("Reconnecting…")
                            case "ended": return qsTr("Shell Ended")
                            case "stopped":
                                switch (page.term.ending) {
                                case "replaced": return qsTr("Open in Another Window")
                                case "off": return qsTr("Turned Off on %1").arg(page.computer)
                                case "unsupported": return qsTr("No Terminal Here")
                                case "full": return qsTr("Too Many Shells Open")
                                case "refused": return qsTr("Couldn’t Open a Shell")
                                case "blocked": return qsTr("Terminal Blocked on the Way")
                                case "unreachable": return qsTr("Can’t Reach the Shell")
                                default: return qsTr("Disconnected")
                                }
                            default: return ""
                            }
                        }
                    }
                    Label {
                        objectName: "terminalCardBody"
                        Layout.fillWidth: true
                        horizontalAlignment: Text.AlignHCenter
                        wrapMode: Text.Wrap
                        color: "#b8b8b8"
                        visible: text.length > 0
                        text: {
                            switch (page.term.state) {
                            case "consent": return qsTr("What you type runs on that computer, with the same access Hermes has there, including its files. Turn it on only for a computer you trust.")
                            case "off": return qsTr("Turn it on to type commands on %1. They run with the same access Hermes has there.").arg(page.computer)
                            case "needs-add-on": return qsTr("The Terminal needs version 0.9.25 or later of the Hermes HQ add-on on %1.").arg(page.computer)
                            case "ended":
                                if (page.term.endedHere)
                                    return qsTr("You ended this shell.")
                                if (page.term.hasExitCode)
                                    return qsTr("It exited with code %1.").arg(page.term.exitCode)
                                return qsTr("The shell has closed.")
                            case "stopped":
                                switch (page.term.ending) {
                                case "replaced": return qsTr("This shell was opened somewhere else in the app.")
                                case "off": return qsTr("The Terminal was turned off on that computer. To turn it back on, delete terminal.off from the Hermes HQ add-on’s data folder there.")
                                case "unsupported": return qsTr("%1 can’t open a terminal. On a Windows computer, run hermes pm repair there, then restart Hermes.").arg(page.computer)
                                case "full": return qsTr("%1 has 8 shells open. Close a tab or end one in another window, or wait a few minutes.").arg(page.computer)
                                case "refused": return page.term.endingReason.length > 0 ? page.term.endingReason : qsTr("The computer refused the terminal.")
                                case "blocked": return qsTr("Something between this PC and %1 turned the Terminal away. If you set up the connection with the Hermes HQ connect command, run that command again on %1 to update it, then try again.").arg(page.computer)
                                case "unreachable": return qsTr("%1 didn’t open a shell after several tries. Check that Hermes is running there, then try again.").arg(page.computer)
                                default: return qsTr("The link to %1 closed.").arg(page.computer)
                                }
                            default: return ""
                            }
                        }
                    }
                    RowLayout {
                        Layout.alignment: Qt.AlignHCenter
                        spacing: 10
                        Button {
                            objectName: "terminalCardSecondary"
                            visible: page.term.state === "consent"
                            flat: true
                            font.capitalization: Font.MixedCase
                            text: qsTr("Not Now")
                            onClicked: page.term.notNow()
                        }
                        AccentButton {
                            objectName: "terminalCardPrimary"
                            visible: text.length > 0
                            text: {
                                if (page.term.state === "consent" || page.term.state === "off")
                                    return qsTr("Turn On")
                                if (page.term.state === "needs-add-on")
                                    return qsTr("Try Again")
                                if (page.term.state === "ended")
                                    return qsTr("New Shell")
                                if (page.term.state === "stopped") {
                                    switch (page.term.ending) {
                                    case "replaced": return qsTr("Open Here")
                                    case "full":
                                    case "refused":
                                    case "blocked":
                                    case "unreachable": return qsTr("Try Again")
                                    default: return ""
                                    }
                                }
                                return ""
                            }
                            onClicked: {
                                if (page.term.state === "consent" || page.term.state === "off")
                                    page.term.turnOn()
                                else if (page.term.state === "needs-add-on")
                                    page.term.retryAddOn()
                                else if (page.term.state === "ended")
                                    page.term.newShell()
                                else if (page.term.ending === "replaced")
                                    page.term.openHere()
                                else
                                    page.term.tryAgain()
                            }
                        }
                    }
                }
            }
        }

        RowLayout {
            visible: page.term.stage === "terminal"
            Layout.fillWidth: true
            Layout.leftMargin: 12
            Layout.rightMargin: 16
            Layout.bottomMargin: 8
            spacing: 4
            Button {
                objectName: "terminalCopyAll"
                flat: true
                focusPolicy: Qt.NoFocus
                font.capitalization: Font.MixedCase
                text: qsTr("Copy All")
                onClicked: page.term.copyAll()
            }
            Button {
                objectName: "terminalPaste"
                enabled: page.term.live
                flat: true
                focusPolicy: Qt.NoFocus
                font.capitalization: Font.MixedCase
                text: qsTr("Paste")
                onClicked: page.term.requestPaste()
            }
            Button {
                objectName: "terminalSelectText"
                flat: true
                focusPolicy: Qt.NoFocus
                font.capitalization: Font.MixedCase
                text: qsTr("Select Text…")
                onClicked: {
                    selectText.text = page.term.allText()
                    selectTextDialog.open()
                }
            }
            Item { Layout.fillWidth: true }
            Label {
                objectName: "terminalShell"
                color: theme.colors.muted
                elide: Text.ElideRight
                text: page.term.terminalTitle
            }
            Button {
                objectName: "terminalEndShell"
                enabled: page.term.live
                flat: true
                focusPolicy: Qt.NoFocus
                font.capitalization: Font.MixedCase
                text: qsTr("End Shell")
                onClicked: page.term.endShell()
            }
        }
    }

    Menu {
        id: terminalMenu
        objectName: "terminalMenu"
        MenuItem {
            objectName: "terminalMenuNewTab"
            text: qsTr("New Tab")
            enabled: page.term.canAddTab
            onTriggered: page.term.newTab()
        }
        MenuItem {
            objectName: "terminalMenuCloseTab"
            text: qsTr("Close Tab")
            enabled: page.term.tabCount > 1
            onTriggered: page.closeTabAt(page.term.current)
        }
        MenuItem {
            objectName: "terminalMenuRename"
            text: qsTr("Rename Tab…")
            onTriggered: renameDialog.ask(page.term.current,
                page.term.tabs[page.term.current] ? page.term.tabs[page.term.current].title : "")
        }
        MenuItem {
            objectName: "terminalMenuMoveLeft"
            text: qsTr("Move Left")
            enabled: page.term.current > 0
            onTriggered: page.term.moveTab(page.term.current, page.term.current - 1)
        }
        MenuItem {
            objectName: "terminalMenuMoveRight"
            text: qsTr("Move Right")
            enabled: page.term.current < page.term.tabCount - 1
            onTriggered: page.term.moveTab(page.term.current, page.term.current + 1)
        }
        MenuItem {
            objectName: "terminalMenuCopyAll"
            text: qsTr("Copy All")
            onTriggered: page.term.copyAll()
        }
        MenuItem {
            objectName: "terminalMenuSelectText"
            text: qsTr("Select Text…")
            onTriggered: {
                selectText.text = page.term.allText()
                selectTextDialog.open()
            }
        }
        MenuItem {
            objectName: "terminalMenuPaste"
            text: qsTr("Paste")
            enabled: page.term.live
            onTriggered: page.term.requestPaste()
        }
        MenuItem {
            objectName: "terminalMenuEndShell"
            text: qsTr("End Shell")
            enabled: page.term.live
            onTriggered: page.term.endShell()
        }
    }
}
