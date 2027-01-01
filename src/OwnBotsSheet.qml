// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Bots on this computer (docs/own-bots.md): which model the Bot asks, and its key. Ollama on this computer needs
// no key; any other provider takes the key you paste, kept on this computer only and never shown again. Claude Code and
// Codex are the apps you installed and signed in to: they need no address or key, and the model is their own default.
Dialog {
    id: sheet
    objectName: "ownBotsSheet"
    parent: Overlay.overlay
    anchors.centerIn: parent
    modal: true
    width: Math.min(parent ? parent.width - 40 : 520, 520)
    title: qsTr("Bots on This Computer")
    readonly property var own: backend.ownBots
    readonly property var choices: [
        { provider: "openai", name: qsTr("Ollama on this computer"), address: "http://127.0.0.1:11434/v1", model: "llama3.2", key: false },
        { provider: "openai", name: qsTr("OpenAI"), address: "https://api.openai.com/v1", model: "gpt-5", key: true },
        { provider: "anthropic", name: qsTr("Anthropic"), address: "", model: "claude-sonnet-5", key: true },
        { provider: "openai", name: qsTr("OpenRouter"), address: "https://openrouter.ai/api/v1", model: "", key: true },
        { provider: "openai", name: qsTr("Another address"), address: "", model: "", key: true },
        { provider: "claude-code", name: qsTr("Claude Code on this computer"), address: "", model: "", key: false, app: true },
        { provider: "codex", name: qsTr("Codex on this computer"), address: "", model: "", key: false, app: true }]
    readonly property bool installed: !choice.app || !own.bot || !own.bot.apps || own.bot.apps[choice.provider] !== false
    readonly property var choice: choices[pick.currentIndex] || choices[0]
    property string said: ""

    function ask() {
        said = ""
        key.text = ""
        // The Bot on show, when the chat is on this computer; else the first.
        own.botName = backend.onOwnBots && backend.botProfile.length > 0 ? backend.botProfile : "default"
        own.loadBot()
        own.loadAllowed()
        own.loadNotes()
        own.loadSpending()
        notesBox.text = ""
        open()
    }
    // The saved Bot, shown as the choice it matches.
    function showSaved() {
        const b = own.bot
        if (!b || !b.provider)
            return
        let at = choices.findIndex(c => c.provider === b.provider && c.address === (b.base_url || ""))
        if (at < 0)
            at = b.provider === "anthropic" ? 2 : b.provider === "claude-code" ? 5 : b.provider === "codex" ? 6 : 4
        pick.currentIndex = at
        address.text = b.base_url || ""
        model.text = b.model === "default" ? "" : (b.model || "")
    }
    Connections {
        target: sheet.own
        function onChanged() { if (sheet.opened && !sheet.own.busy) sheet.showSaved() }
        function onSaved(ok, words) {
            sheet.said = words
            if (ok)
                key.text = ""
        }
    }

    footer: DialogButtonBox {
        Button {
            text: qsTr("Close")
            DialogButtonBox.buttonRole: DialogButtonBox.RejectRole
        }
        Button {
            objectName: "ownBotsSave"
            text: qsTr("Save")
            highlighted: true
            enabled: !sheet.own.busy && (sheet.choice.app ? sheet.installed
                     : model.text.trim().length > 0 && (sheet.choice.provider === "anthropic" || address.text.trim().length > 0))
            onClicked: sheet.own.saveBot(sheet.choice.provider, address.text, model.text, key.text, false)
        }
    }

    // Taller than the window on a small screen: it scrolls.
    height: Math.min(parent ? parent.height - 40 : 700, implicitHeight)
    ScrollView {
        id: scroller
        anchors.fill: parent
        contentWidth: availableWidth
        implicitHeight: column.implicitHeight
        clip: true
    ColumnLayout {
        id: column
        width: scroller.availableWidth
        spacing: 8
        Label {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            color: theme.colors.muted
            text: qsTr("Your Bot runs in Lookout on this computer and asks the model you choose here.")
        }
        ComboBox {
            id: pick
            objectName: "ownBotsProvider"
            Layout.fillWidth: true
            model: sheet.choices.map(c => c.name)
            onActivated: {
                address.text = sheet.choice.address
                if (sheet.choice.model.length > 0 || sheet.choice.app)
                    model.text = sheet.choice.model
            }
        }
        TextField {
            id: address
            objectName: "ownBotsAddress"
            Layout.fillWidth: true
            visible: sheet.choice.provider !== "anthropic" && !sheet.choice.app
            placeholderText: qsTr("Address, like https://example.com/v1")
            selectByMouse: true
        }
        TextField {
            id: model
            objectName: "ownBotsModel"
            Layout.fillWidth: true
            placeholderText: sheet.choice.app ? qsTr("Model (leave empty for its own default)") : qsTr("Model")
            selectByMouse: true
        }
        TextField {
            id: key
            objectName: "ownBotsKey"
            Layout.fillWidth: true
            visible: sheet.choice.key
            echoMode: TextInput.Password
            placeholderText: sheet.own.bot && sheet.own.bot.has_key ? qsTr("Key saved. Paste a new one to change it.") : qsTr("API key")
        }
        Label {
            objectName: "ownBotsApp"
            Layout.fillWidth: true
            visible: sheet.choice.app === true
            wrapMode: Text.Wrap
            color: sheet.installed ? theme.colors.muted : theme.colors.red
            text: !sheet.installed ? (sheet.choice.provider === "codex" ? qsTr("Codex isn't installed on this computer. Install it and sign in first.")
                                                                         : qsTr("Claude Code isn't installed on this computer. Install it and sign in first."))
                  : qsTr("It runs in the Bot's own folder, signed in as you. Each command and each change to a file asks you first.")
        }
        OwnBotsAccess {
            Layout.fillWidth: true
            Layout.topMargin: 8
            own: sheet.own
        }
        // Its notes: what it keeps for every later chat, as it saved them with remember; yours to change.
        Label {
            Layout.topMargin: 8
            text: qsTr("Notes")
            color: theme.colors.muted
            font.pixelSize: 12
            font.bold: true
        }
        ScrollView {
            Layout.fillWidth: true
            Layout.preferredHeight: 90
            contentWidth: availableWidth
            TextArea {
                id: notesBox
                objectName: "ownBotsNotes"
                wrapMode: TextEdit.Wrap
                placeholderText: qsTr("Nothing yet. The Bot saves lasting facts here, and you can too.")
                Connections {
                    target: sheet.own
                    function onChanged() { if (!notesBox.activeFocus) notesBox.text = sheet.own.notes }
                }
            }
        }
        Button {
            objectName: "ownBotsNotesSave"
            Layout.alignment: Qt.AlignRight
            flat: true
            font.capitalization: Font.MixedCase
            text: qsTr("Save Notes")
            enabled: notesBox.text !== sheet.own.notes
            onClicked: sheet.own.saveNotes(notesBox.text)
        }
        OwnBotsSpending {
            Layout.fillWidth: true
            Layout.topMargin: 8
            own: sheet.own
        }
        OwnBotsBackup {
            Layout.fillWidth: true
            Layout.topMargin: 8
            own: sheet.own
        }
        // Always Allow's rules, each taken back with Remove; the Bot then asks again.
        Label {
            Layout.topMargin: 8
            visible: sheet.own.allowed.length > 0
            text: qsTr("Always allowed")
            color: theme.colors.muted
            font.pixelSize: 12
            font.bold: true
        }
        Repeater {
            objectName: "ownBotsAllowed"
            model: sheet.own.allowed
            delegate: RowLayout {
                required property var modelData
                required property int index
                Layout.fillWidth: true
                Label {
                    Layout.fillWidth: true
                    text: modelData.words
                    font.family: "monospace"
                    elide: Text.ElideRight
                    ToolTip.visible: hovered.hovered
                    ToolTip.text: modelData.words
                    HoverHandler { id: hovered }
                }
                Button {
                    objectName: "ownBotsAllowedRemove-" + index
                    flat: true
                    font.capitalization: Font.MixedCase
                    text: qsTr("Remove")
                    onClicked: sheet.own.removeAllowed(modelData.bot, modelData.tool, modelData.what)
                }
            }
        }
        Label {
            objectName: "ownBotsSaid"
            Layout.fillWidth: true
            visible: text.length > 0
            wrapMode: Text.Wrap
            color: sheet.own.error.length > 0 ? theme.colors.red : theme.colors.muted
            text: sheet.own.error.length > 0 ? sheet.own.error : sheet.said
        }
    }
    }
}
