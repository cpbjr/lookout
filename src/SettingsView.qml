// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Settings (HQ's spec 1x-settings §3, §6 and §8): the gateway in use and the others saved, each bot with Edit, New
// Bot, Capabilities, and About. The look follows Omarchy's theme and language, so there's nothing to set for it here.
Item {
    id: page
    objectName: "settingsView"

    function stateWords() {
        switch (backend.status) {
        case "connected": return qsTr("Connected")
        case "connecting": return qsTr("Connecting…")
        default: return qsTr("Offline")
        }
    }
    function cardLine() {
        const parts = [page.stateWords()]
        if (backend.bots.count > 0)
            parts.push(qsTr("%n Bots", "", backend.bots.count))
        if (backend.hermesVersion.length > 0)
            parts.push("Hermes " + backend.hermesVersion)
        return parts.join(" · ")
    }

    // Edit Bot: its title and what it helps with.
    Dialog {
        id: editDialog
        objectName: "editBotDialog"
        property string profile: ""
        property var before: ({})
        readonly property bool dirty: editTitle.text.trim() !== (before.title || "").trim()
                                      || editDescription.text.trim() !== (before.description || "").trim()
        function ask(profile) {
            editDialog.profile = profile
            editDialog.before = backend.botDetails(profile)
            editTitle.text = before.title || ""
            editDescription.text = before.description || ""
            editError.text = ""
            open()
        }
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        title: qsTr("Edit Bot")
        background: Rectangle {
            color: theme.background
            border.color: theme.colors.selection
            radius: theme.radius
        }
        Connections {
            target: backend
            function onBotSaved(profile) {
                if (editDialog.visible && profile === editDialog.profile)
                    editDialog.close()
            }
            function onBotWriteFailed(title, reason) {
                if (editDialog.visible)
                    editError.text = reason.length > 0 ? title + ": " + reason : title
            }
        }
        contentItem: ColumnLayout {
            spacing: 8
            Label {
                Layout.preferredWidth: 380
                wrapMode: Text.Wrap
                color: theme.colors.muted
                text: qsTr("Appearance and role for %1.").arg(editDialog.before.name || "")
            }
            Label { text: qsTr("Title") }
            TextField {
                id: editTitle
                objectName: "editBotTitle"
                Layout.fillWidth: true
                placeholderText: editDialog.before.name || ""
                selectByMouse: true
            }
            Label { text: qsTr("Description") }
            TextArea {
                id: editDescription
                objectName: "editBotDescription"
                Layout.fillWidth: true
                Layout.preferredHeight: 90
                wrapMode: TextEdit.Wrap
                placeholderText: qsTr("What should this bot help with?")
                selectByMouse: true
            }
            Label {
                id: editError
                objectName: "editBotError"
                Layout.preferredWidth: 380
                visible: text.length > 0
                wrapMode: Text.Wrap
                color: theme.colors.red
            }
            RowLayout {
                Layout.alignment: Qt.AlignRight
                Button {
                    flat: true
                    font.capitalization: Font.MixedCase
                    text: qsTr("Cancel")
                    onClicked: editDialog.close()
                }
                Button {
                    objectName: "editBotSave"
                    font.capitalization: Font.MixedCase
                    text: backend.botWriting ? qsTr("Saving…") : qsTr("Save")
                    enabled: editDialog.dirty && !backend.botWriting
                    onClicked: backend.editBot(editDialog.profile, editTitle.text, editDescription.text)
                }
            }
        }
    }

    // New Bot: a name (its profile), a title and what it helps with.
    Dialog {
        id: newDialog
        Connections {
            target: backend.settings
            function onNewBotAsked() { newDialog.ask() }
        }
        objectName: "newBotDialog"
        readonly property var check: backend.newBotCheck(newName.text, newTitle.text)
        function ask() {
            newName.text = ""
            newTitle.text = ""
            newDescription.text = ""
            newError.text = ""
            open()
        }
        onOpened: newName.forceActiveFocus()
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        title: qsTr("New Bot")
        background: Rectangle {
            color: theme.background
            border.color: theme.colors.selection
            radius: theme.radius
        }
        Connections {
            target: backend
            function onBotSaved(profile) {
                if (newDialog.visible && profile === newDialog.check.slug)
                    newDialog.close()
            }
            function onBotWriteFailed(title, reason) {
                if (newDialog.visible)
                    newError.text = reason.length > 0 ? title + ": " + reason : title
            }
        }
        contentItem: ColumnLayout {
            spacing: 8
            Label {
                Layout.preferredWidth: 380
                wrapMode: Text.Wrap
                color: theme.colors.muted
                text: qsTr("A named teammate with its own memory, skills, and chat. It can message your other agents.")
            }
            Label { text: qsTr("Name") }
            TextField {
                id: newName
                objectName: "newBotName"
                Layout.fillWidth: true
                placeholderText: "inbox-triage"
                selectByMouse: true
            }
            Label {
                objectName: "newBotTaken"
                visible: newDialog.check.taken
                text: qsTr("An agent named “%1” already exists.").arg(newDialog.check.slug)
                color: theme.accent
            }
            Label { text: qsTr("Title") }
            TextField {
                id: newTitle
                objectName: "newBotTitle"
                Layout.fillWidth: true
                placeholderText: "Inbox Triage"
                selectByMouse: true
            }
            Label { text: qsTr("Description") }
            TextArea {
                id: newDescription
                objectName: "newBotDescription"
                Layout.fillWidth: true
                Layout.preferredHeight: 90
                wrapMode: TextEdit.Wrap
                placeholderText: qsTr("What should this bot help with?")
                selectByMouse: true
            }
            Label {
                id: newError
                objectName: "newBotError"
                Layout.preferredWidth: 380
                visible: text.length > 0
                wrapMode: Text.Wrap
                color: theme.colors.red
            }
            RowLayout {
                Layout.alignment: Qt.AlignRight
                Button {
                    flat: true
                    font.capitalization: Font.MixedCase
                    text: qsTr("Cancel")
                    onClicked: newDialog.close()
                }
                Button {
                    objectName: "newBotCreate"
                    font.capitalization: Font.MixedCase
                    text: backend.botWriting ? qsTr("Creating…") : qsTr("Create")
                    enabled: newDialog.check.valid && !newDialog.check.taken && !backend.botWriting
                             && backend.status === "connected"
                    onClicked: {
                        newError.text = ""
                        backend.createBot(newName.text, newTitle.text, newDescription.text)
                    }
                }
            }
        }
    }

    DiagnosticsView {
        anchors.fill: parent
        visible: backend.settings.section === "diagnostics"
    }
    StatusView {
        anchors.fill: parent
        visible: backend.settings.section === "status"
    }
    UsageView {
        anchors.fill: parent
        visible: backend.settings.section === "usage"
    }
    SpawnTreeView {
        anchors.fill: parent
        visible: backend.settings.section === "spawn"
    }
    WebhooksView {
        anchors.fill: parent
        visible: backend.settings.section === "webhooks"
    }
    ProfilesView {
        anchors.fill: parent
        visible: backend.settings.section === "profiles"
    }
    ProvidersView {
        anchors.fill: parent
        visible: backend.settings.section === "providers"
    }
    PasswordsView {
        anchors.fill: parent
        visible: backend.settings.section === "passwords"
    }
    DelegationView {
        anchors.fill: parent
        visible: backend.settings.section === "subagents"
    }
    MessagingView {
        anchors.fill: parent
        visible: backend.settings.section === "messaging"
    }
    VoiceView {
        anchors.fill: parent
        visible: backend.settings.section === "voice"
    }
    DeviceAccessView {
        anchors.fill: parent
        visible: backend.settings.section === "device"
    }
    StarMapView {
        anchors.fill: parent
        visible: backend.settings.section === "starmap"
    }
    ImportView {
        anchors.fill: parent
        visible: backend.settings.section === "import"
    }
    WorkspaceView {
        anchors.fill: parent
        visible: backend.settings.section === "files" || backend.settings.section === "review"
    }
    TerminalView {
        anchors.fill: parent
        visible: backend.settings.section === "terminal"
    }

    ScrollView {
        anchors.fill: parent
        contentWidth: availableWidth
        visible: backend.settings.section === ""
        ColumnLayout {
            width: parent.width
            spacing: 6

            // The gateway in use.
            Rectangle {
                objectName: "gatewayCard"
                Layout.fillWidth: true
                Layout.margins: 16
                implicitHeight: card.implicitHeight + 24
                radius: theme.radius
                color: theme.colors.selection
                ColumnLayout {
                    id: card
                    anchors.fill: parent
                    anchors.margins: 12
                    spacing: 2
                    Label {
                        objectName: "gatewayCardName"
                        text: backend.gatewayName
                        font.pixelSize: 18
                        font.bold: true
                    }
                    RowLayout {
                        spacing: 6
                        Rectangle {
                            width: 8
                            height: 8
                            radius: 4
                            color: backend.status === "connected" ? theme.colors.green
                                 : backend.status === "connecting" ? theme.colors.orange : theme.colors.red
                        }
                        Label {
                            objectName: "gatewayCardLine"
                            text: page.cardLine()
                            color: theme.colors.muted
                        }
                    }
                    Label {
                        objectName: "gatewayCardAddress"
                        text: backend.gatewayAddress
                        color: theme.colors.muted
                        font.pixelSize: 12
                    }
                }
            }

            Flow {
                Layout.fillWidth: true
                Layout.leftMargin: 8
                Layout.rightMargin: 8
                spacing: 2
                Button {
                    objectName: "settingsProviders"
                    flat: true
                    font.capitalization: Font.MixedCase
                    text: qsTr("Providers") + "  ›"
                    enabled: backend.status === "connected"
                    onClicked: backend.settings.open("providers")
                }
                Button {
                    objectName: "settingsPasswords"
                    flat: true
                    font.capitalization: Font.MixedCase
                    text: qsTr("Passwords") + "  ›"
                    enabled: backend.status === "connected"
                    onClicked: backend.settings.open("passwords")
                }
                Button {
                    objectName: "settingsSubagents"
                    flat: true
                    font.capitalization: Font.MixedCase
                    text: qsTr("Subagents") + "  ›"
                    enabled: backend.status === "connected"
                    onClicked: backend.settings.open("subagents")
                }
                Button {
                    objectName: "settingsProfiles"
                    flat: true
                    font.capitalization: Font.MixedCase
                    text: qsTr("Bot Profiles") + "  ›"
                    enabled: backend.status === "connected"
                    onClicked: backend.settings.open("profiles")
                }
                Button {
                    objectName: "settingsStatus"
                    flat: true
                    font.capitalization: Font.MixedCase
                    text: qsTr("Status & Maintenance") + "  ›"
                    enabled: backend.status === "connected"
                    onClicked: backend.settings.open("status")
                }
                Button {
                    objectName: "settingsSpawn"
                    flat: true
                    font.capitalization: Font.MixedCase
                    text: qsTr("Spawn Tree") + "  ›"
                    enabled: backend.status === "connected"
                    onClicked: backend.settings.open("spawn")
                }
                Button {
                    objectName: "settingsWebhooks"
                    flat: true
                    font.capitalization: Font.MixedCase
                    text: qsTr("Webhooks") + "  ›"
                    enabled: backend.status === "connected"
                    onClicked: backend.settings.open("webhooks")
                }
                Button {
                    objectName: "settingsUsage"
                    flat: true
                    font.capitalization: Font.MixedCase
                    text: qsTr("Usage") + "  ›"
                    enabled: backend.status === "connected"
                    onClicked: backend.settings.open("usage")
                }
                Button {
                    objectName: "settingsFiles"
                    flat: true
                    font.capitalization: Font.MixedCase
                    text: qsTr("Files") + "  ›"
                    enabled: backend.status === "connected"
                    onClicked: backend.settings.open("files")
                }
                Button {
                    objectName: "settingsReview"
                    flat: true
                    font.capitalization: Font.MixedCase
                    text: qsTr("Review") + "  ›"
                    enabled: backend.status === "connected"
                    onClicked: backend.settings.open("review")
                }
                Button {
                    objectName: "settingsTerminal"
                    flat: true
                    font.capitalization: Font.MixedCase
                    text: qsTr("Terminal") + "  ›"
                    enabled: backend.status === "connected"
                    onClicked: backend.settings.open("terminal")
                }
                Button {
                    objectName: "settingsStarMap"
                    flat: true
                    font.capitalization: Font.MixedCase
                    text: qsTr("Star Map") + "  ›"
                    enabled: backend.status === "connected"
                    onClicked: backend.settings.open("starmap")
                }
            }

            Label {
                Layout.leftMargin: 16
                text: qsTr("Gateways")
                color: theme.colors.muted
                font.pixelSize: 12
                font.bold: true
            }
            Repeater {
                // The one in use shows even when none is saved yet, as when it came from the command line.
                model: backend.gateways.length > 0 ? backend.gateways : [backend.gatewayName]
                delegate: ItemDelegate {
                    required property int index
                    required property string modelData
                    objectName: "settingsGateway-" + index
                    Layout.fillWidth: true
                    Layout.leftMargin: 8
                    Layout.rightMargin: 8
                    text: (modelData === backend.gatewayName ? "✓  " : "    ") + modelData
                    onClicked: if (modelData !== backend.gatewayName) backend.use(modelData)
                }
            }
            // HQ 2's Run Bots on this computer: Lookout runs a Bot itself, with the model you choose.
            ItemDelegate {
                objectName: "settingsOwnBots"
                Layout.fillWidth: true
                Layout.leftMargin: 8
                Layout.rightMargin: 8
                visible: backend.ownBots.available
                text: "    " + (backend.usingOwnBots ? qsTr("Bots on this computer…") : qsTr("Run Bots on this computer"))
                onClicked: {
                    if (!backend.usingOwnBots)
                        backend.runOwnBots()
                    ownBotsSheet.ask()
                }
            }
            Label {
                objectName: "settingsOwnBotsError"
                Layout.leftMargin: 16
                Layout.rightMargin: 16
                Layout.fillWidth: true
                visible: backend.ownBots.error.length > 0 && !ownBotsSheet.visible
                wrapMode: Text.Wrap
                color: theme.colors.red
                font.pixelSize: 12
                text: backend.ownBots.error
            }
            OwnBotsSheet { id: ownBotsSheet }
            Label {
                Layout.leftMargin: 16
                Layout.rightMargin: 16
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: theme.colors.muted
                font.pixelSize: 12
                text: backend.gateways.length > 1
                      ? qsTr("Each gateway keeps its own chats and sign-in. Switching doesn’t sign you out, and approvals still come from every saved gateway.")
                      : qsTr("Add another gateway with lookout setup in a terminal to switch between them here.")
            }

            Label {
                Layout.leftMargin: 16
                Layout.topMargin: 12
                text: qsTr("Bots")
                color: theme.colors.muted
                font.pixelSize: 12
                font.bold: true
            }
            Repeater {
                model: backend.bots
                delegate: ItemDelegate {
                    required property int index
                    required property string profile
                    required property string name
                    objectName: "settingsBot-" + index
                    Layout.fillWidth: true
                    Layout.leftMargin: 8
                    Layout.rightMargin: 8
                    text: name
                    onClicked: editDialog.ask(profile)
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Edit %1").arg(name)
                }
            }
            RowLayout {
                Layout.leftMargin: 8
                Button {
                    objectName: "newBotButton"
                    flat: true
                    font.capitalization: Font.MixedCase
                    text: "+  " + qsTr("New Bot…")
                    enabled: backend.status === "connected"
                    onClicked: newDialog.ask()
                }
                Button {
                    objectName: "settingsMessaging"
                    flat: true
                    font.capitalization: Font.MixedCase
                    text: qsTr("Messaging") + "  ›"
                    enabled: backend.status === "connected"
                    onClicked: backend.settings.open("messaging")
                }
                Button {
                    objectName: "settingsVoice"
                    flat: true
                    font.capitalization: Font.MixedCase
                    text: qsTr("Voice") + "  ›"
                    enabled: backend.status === "connected"
                    onClicked: backend.settings.open("voice")
                }
                Button {
                    objectName: "settingsDeviceAccess"
                    flat: true
                    font.capitalization: Font.MixedCase
                    text: qsTr("Device Access") + "  ›"
                    enabled: backend.status === "connected"
                    onClicked: backend.settings.open("device")
                }
                Button {
                    objectName: "settingsImport"
                    flat: true
                    font.capitalization: Font.MixedCase
                    text: qsTr("Import Sessions") + "  ›"
                    enabled: backend.status === "connected"
                    onClicked: backend.settings.open("import")
                }
                Button {
                    objectName: "settingsCapabilities"
                    flat: true
                    font.capitalization: Font.MixedCase
                    text: qsTr("Capabilities") + "  ›"
                    enabled: backend.status === "connected"
                    onClicked: backend.capabilities.show(backend.botProfile)
                }
            }

            Label {
                Layout.leftMargin: 16
                Layout.topMargin: 12
                text: qsTr("Chats")
                color: theme.colors.muted
                font.pixelSize: 12
                font.bold: true
            }
            // HQ's Session Strip switch.
            Switch {
                objectName: "settingsChatTabs"
                Layout.leftMargin: 8
                text: qsTr("Chat tabs over each bot's chat")
                checked: backend.chatTabsOn
                onToggled: backend.chatTabsOn = checked
            }

            // HQ 2's Tool calls (Settings › Chat): the steps a reply ran, and how they show.
            Label {
                Layout.leftMargin: 16
                Layout.topMargin: 12
                text: qsTr("Tool calls")
                color: theme.colors.muted
                font.pixelSize: 12
                font.bold: true
            }
            Switch {
                objectName: "settingsShowSteps"
                Layout.leftMargin: 8
                text: qsTr("Show tool steps")
                checked: backend.showToolSteps
                onToggled: backend.showToolSteps = checked
            }
            RowLayout {
                visible: backend.showToolSteps
                Layout.leftMargin: 16
                Layout.rightMargin: 16
                spacing: 12
                Label {
                    Layout.fillWidth: true
                    text: qsTr("Live tool calls")
                }
                ComboBox {
                    id: toolStyleBox
                    objectName: "settingsToolStyle"
                    readonly property var styles: ["line", "rows", "bubbles", "bottom", "header"]
                    model: [qsTr("One line"), qsTr("Rows"), qsTr("Bubbles"), qsTr("At the bottom"), qsTr("In header")]
                    currentIndex: Math.max(0, styles.indexOf(backend.toolStyle))
                    onActivated: index => backend.toolStyle = styles[index]
                }
            }
            Label {
                visible: backend.showToolSteps
                Layout.leftMargin: 16
                Layout.rightMargin: 16
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: theme.colors.muted
                font.pixelSize: 12
                text: ({"line": qsTr("A reply’s steps fold into one line above its words, such as “Worked for 42s · 5 steps”."),
                        "rows": qsTr("Each run of steps is a quiet line you press to open."),
                        "bubbles": qsTr("Each step in its own bubble, commands in a code block, as Hermes posts them in Telegram."),
                        "bottom": qsTr("While the bot works, the line under the chat names each step as it runs. Then they fold into one line."),
                        "header": qsTr("Steps stay out of the chat. The line by the bot’s name shows the step it’s on.")})[backend.toolStyle] || ""
            }
            Switch {
                objectName: "settingsKeepSteps"
                visible: backend.showToolSteps && backend.toolStyle !== "header"
                Layout.leftMargin: 8
                text: qsTr("Show completed tool summaries")
                checked: backend.keepToolSteps
                onToggled: backend.keepToolSteps = checked
            }
            Label {
                visible: backend.showToolSteps && backend.toolStyle !== "header"
                Layout.leftMargin: 16
                Layout.rightMargin: 16
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: theme.colors.muted
                font.pixelSize: 12
                text: qsTr("When off, each step shows while the bot works and clears when it replies. A step that failed stays. Right-click a reply and choose Show Steps to see them again.")
            }

            Label {
                Layout.leftMargin: 16
                Layout.topMargin: 12
                text: qsTr("About")
                color: theme.colors.muted
                font.pixelSize: 12
                font.bold: true
            }
            Label {
                objectName: "settingsAbout"
                Layout.leftMargin: 16
                Layout.rightMargin: 16
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: qsTr("Lookout %1, HQ for Hermes agents on Omarchy. Free software under the GNU GPL v3 or later. Its look and language follow your Omarchy theme and system.").arg(Qt.application.version)
            }
            Button {
                objectName: "settingsDiagnostics"
                Layout.leftMargin: 8
                flat: true
                font.capitalization: Font.MixedCase
                text: qsTr("Diagnostics") + "  ›"
                onClicked: backend.settings.open("diagnostics")
            }
            Item { Layout.preferredHeight: 16 }
        }
    }
}
