// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// The Mac screen setup card (HQ's spec 3x-screen §5.13): Set up with Hermes, Check setup and the readiness line.
ColumnLayout {
    id: card
    objectName: "screenSetupCard"
    property var screen: null
    spacing: 8

    Label {
        objectName: "screenSetupWindows"
        Layout.fillWidth: true
        visible: card.screen.setupWindows
        wrapMode: Text.Wrap
        color: theme.colors.muted
        text: qsTr("Live screen sharing isn’t available on Windows yet. Your bot’s latest screenshots will appear here.")
    }
    Label {
        objectName: "screenSetupHeading"
        Layout.fillWidth: true
        visible: !card.screen.setupWindows
        wrapMode: Text.Wrap
        font.bold: true
        font.pixelSize: 16
        text: card.screen.setupHeading
    }
    ColumnLayout {
        Layout.fillWidth: true
        visible: card.screen.setupPointsShown
        spacing: 6
        Label {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            color: theme.colors.muted
            text: qsTr("Hermes installs a small helper on your Mac and reports its progress in your bot’s chat.")
        }
        Label {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            color: theme.colors.muted
            text: qsTr("Your Mac asks you to approve Screen Recording to view, and Accessibility to click and type.")
        }
        Label {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            color: theme.colors.orange
            text: qsTr("Your whole screen is shared, with pointer and keyboard control, with people who have Screen access on your gateway.")
        }
    }
    RowLayout {
        Layout.fillWidth: true
        visible: card.screen.setupButtonsShown
        spacing: 8
        AccentButton {
            objectName: "screenSetupPrimary"
            text: card.screen.setupPrimary
            enabled: card.screen.setupEnabled
            onClicked: card.screen.requestSetup()
        }
        Button {
            objectName: "screenSetupCheck"
            flat: true
            focusPolicy: Qt.NoFocus
            font.capitalization: Font.MixedCase
            text: card.screen.setupCheck
            enabled: card.screen.setupEnabled
            onClicked: card.screen.checkSetup()
        }
    }
    Label {
        objectName: "screenSetupUpdate"
        Layout.fillWidth: true
        visible: card.screen.setupUpdateShown
        wrapMode: Text.Wrap
        color: theme.colors.muted
        text: qsTr("Hermes will also check whether your gateway needs an update.")
    }
    Label {
        objectName: "screenSetupMessage"
        Layout.fillWidth: true
        visible: card.screen.setupMessageShown
        wrapMode: Text.Wrap
        color: theme.colors.muted
        text: card.screen.setupMessage
    }
    Label {
        objectName: "screenSetupError"
        Layout.fillWidth: true
        visible: card.screen.setupErrorShown
        wrapMode: Text.Wrap
        color: theme.colors.red
        text: card.screen.setupError
    }
}
