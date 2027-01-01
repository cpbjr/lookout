// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Dialogs
import QtQuick.Layouts
import QtQml.Models

ApplicationWindow {
    id: win
    // For Diagnostics: when the window first showed (HQ's spec 3x-diagnostics §2.3).
    onFrameSwapped: if (!readyMarked) { readyMarked = true; backend.diagnostics.markReady() }
    property bool readyMarked: false
    width: 960
    height: 680
    minimumWidth: 520
    minimumHeight: 420
    visible: true
    title: "Lookout"
    color: theme.background

    Material.theme: theme.light ? Material.Light : Material.Dark
    Material.accent: theme.accent
    Material.background: theme.background
    Material.foreground: theme.foreground

    readonly property bool rightToLeft: Qt.application.layoutDirection === Qt.RightToLeft
    readonly property bool connected: backend.status === "connected"

    // Where Lookout's window is, so a browser preview opens as a Chrome window beside it.
    function syncBrowserWindow() {
        backend.browser.setWindowGeometry(x, y, width, height)
    }
    onXChanged: syncBrowserWindow()
    onYChanged: syncBrowserWindow()
    onWidthChanged: syncBrowserWindow()
    onHeightChanged: syncBrowserWindow()
    Component.onCompleted: syncBrowserWindow()

    function statusText() {
        switch (backend.status) {
        case "no-gateway": return qsTr("No gateway yet. Add one with lookout add-gateway in a terminal.")
        case "no-password": return qsTr("Your keyring has no password for %1.").arg(backend.gatewayName)
        case "signing-in": return qsTr("Signing in to %1").arg(backend.gatewayName)
        case "connecting": return qsTr("Connecting to %1").arg(backend.gatewayName)
        case "connected": return qsTr("Connected to %1").arg(backend.gatewayName)
        case "sign-in-failed": return backend.gatewayKind === "nous"
                                      ? qsTr("Your Nous sign-in for %1 has ended. Run lookout sign-in %1 in a terminal to sign in again.").arg(backend.gatewayName)
                                      : qsTr("%1 refused the username or password.").arg(backend.gatewayName)
        default: return qsTr("Can't reach %1. Trying again.").arg(backend.gatewayName)
        }
    }

    // The offline screen's words for why a gateway can't be reached (HQ's spec 3x-offline, §3.5).
    function offlineTitle(reason) {
        switch (reason) {
        case "network": return qsTr("You're offline")
        case "tailscale-off": return qsTr("Turn on Tailscale")
        case "timeout": return qsTr("Hermes isn't answering")
        case "tls": return qsTr("Can't verify Hermes")
        case "rate-limited": return qsTr("Hermes is busy")
        case "host-rejected": return qsTr("Hermes isn't accepting this address")
        default: return qsTr("Can't reach Hermes")
        }
    }
    function offlineRecovery(reason) {
        switch (reason) {
        case "network": return qsTr("This computer isn't connected to a network. Lookout reconnects as soon as it is.")
        case "tailscale-off": return qsTr("Turn on Tailscale to reach the computer running Hermes. Lookout reconnects as soon as it's on.")
        case "tls": return qsTr("This computer doesn't trust the HTTPS certificate of the computer running Hermes. Lookout keeps trying. If this goes on, add the gateway again with an address it can trust.")
        case "rate-limited": return qsTr("It's limiting sign-ins right now. Lookout will try again shortly.")
        case "host-rejected": return qsTr("Hermes no longer accepts connections at the saved address. On the computer running Hermes, check HERMES_DASHBOARD_PUBLIC_URL in ~/.hermes/.env. Lookout keeps trying.")
        case "not-hermes": return qsTr("The saved address answered, but not as Hermes. Lookout keeps trying. Check the computer running Hermes, or add the gateway again with its current address.")
        default: return qsTr("The computer running Hermes may be asleep or on another network. Lookout keeps trying.")
        }
    }

    // Back to the window is a reason to try an unreachable gateway at once.
    Connections {
        target: Qt.application
        function onStateChanged() {
            if (Qt.application.state === Qt.ApplicationActive)
                backend.retryNow()
        }
    }

    // Enter sends; while a reply runs, Send While Replying (or `mode`, for one message) decides whether it
    // goes into the reply or waits in the queue. With nothing typed, the next queued message goes.
    readonly property font monoFont: Qt.font({family: "monospace", pointSize: win.font.pointSize})
    // The slash menu's chosen row, -1 for none: no row is chosen when it opens, so Enter sends what's typed.
    property int slashIndex: -1
    function openTable(table) {
        tableSheet.table = table
        tableSheet.copied = false
        tableSheet.open()
    }
    function showSlashRow() {
        const rows = backend.slash.rows
        for (let i = 0; i < rows.length; ++i)
            if (rows[i].index === win.slashIndex)
                slashList.positionViewAtIndex(i, ListView.Contain)
    }
    function pickSlash(index) {
        const chosen = backend.slash.pick(index)
        if (!chosen.action)
            return
        if (chosen.action === "send") {
            composer.text = chosen.text
            backend.slash.close()
            win.sendComposer()
        } else {
            composer.text = chosen.text
            composer.cursorPosition = composer.text.length
        }
        composer.forceActiveFocus()
    }

    function sendComposer(mode) {
        if (win.queueEditing) {
            win.saveQueueEdit()
            return
        }
        if (win.editingKey !== 0) {
            win.saveMessageEdit()
            return
        }
        if (backend.chatViewOnlyReason.length > 0) {
            return
        }
        // A voice memo waiting in the field goes, with whatever was typed after it.
        if (backend.memo.hasDraft && backend.tray.count === 0) {
            if (backend.memo.sendDraft(composer.text))
                composer.clear()
            chat.following = true
            return
        }
        if (composer.text.trim().length === 0 && backend.tray.count === 0) {
            backend.sendFromEmptyField()
            return
        }
        if (backend.send(composer.text, mode || "")) {
            composer.clear()
            chat.following = true
        }
    }

    // Editing a queued message borrows the composer, and gives back whatever draft was in it (spec 3x, §15.5).
    // So does editing a message you sent, which runs the chat again from your edit.
    readonly property bool queueEditing: backend.queue.editingId !== ""
    property int editingKey: 0
    readonly property bool editing: queueEditing || editingKey !== 0
    property string setAside: ""
    function editMessage(key, words) {
        if (editing)
            return
        editingKey = key
        setAside = composer.text
        composer.text = words
        composer.cursorPosition = composer.length
        composer.forceActiveFocus()
    }
    function endMessageEdit() {
        editingKey = 0
        endQueueEdit()
    }
    function saveMessageEdit() {
        const key = editingKey
        const words = composer.text
        if (words.trim().length === 0)
            return
        if (backend.hasLaterMessages(key)) {
            confirm.ask(qsTr("Send edit?"),
                        qsTr("Everything after this message is removed from the chat, and it runs again from your edit."),
                        qsTr("Send and rerun"), () => { if (backend.editMessage(key, words)) win.endMessageEdit() })
            return
        }
        if (backend.editMessage(key, words))
            endMessageEdit()
    }
    function editQueued(id) {
        const words = backend.editQueued(id)
        if (words === "")
            return
        setAside = composer.text
        composer.text = words
        composer.cursorPosition = composer.length
        composer.forceActiveFocus()
    }
    function endQueueEdit() {
        composer.text = setAside
        setAside = ""
    }
    function saveQueueEdit() {
        if (backend.saveQueued(composer.text))
            endQueueEdit()
    }
    function cancelQueueEdit() {
        backend.cancelQueuedEdit()
        endQueueEdit()
    }
    // Find in the chat (Ctrl+F): every match marked, the current one more strongly, newest first.
    property bool finding: false
    property string findQuery: ""
    property var findMatches: []
    property int findIndex: -1
    readonly property var findCurrent: findIndex >= 0 && findIndex < findMatches.length ? findMatches[findIndex] : null
    readonly property color findColor: Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.3)
    readonly property color findCurrentColor: Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.75)
    function openFind() {
        finding = true
        findField.forceActiveFocus()
        findField.selectAll()
    }
    function closeFind() {
        finding = false
        findQuery = ""
        findMatches = []
        findIndex = -1
        composer.forceActiveFocus()
    }
    // `keep`: the chat changed under the find, so it stays on the match it was on where it can.
    function runFind(keep) {
        const was = findCurrent
        findMatches = findQuery.trim().length > 0 ? backend.find(findQuery) : []
        let at = findMatches.length - 1
        if (keep && was) {
            for (let i = 0; i < findMatches.length; ++i)
                if (findMatches[i].row === was.row && findMatches[i].piece === was.piece && findMatches[i].start === was.start)
                    at = i
        }
        findIndex = at
        if (!keep)
            showFindMatch()
    }
    function stepFind(by) {
        if (findMatches.length === 0)
            return
        findIndex = (findIndex + by + findMatches.length) % findMatches.length
        showFindMatch()
    }
    function showFindMatch() {
        if (!findCurrent)
            return
        chat.following = false
        chat.positionViewAtIndex(findCurrent.row, ListView.Center)
    }

    // What each way of sending does, for the Send button's menu.
    function modeName(mode) {
        switch (mode) {
        case "steer": return qsTr("Steer")
        case "queue": return qsTr("Queue")
        default: return qsTr("Auto")
        }
    }
    function modeExplanation(mode) {
        switch (mode) {
        case "steer": return backend.busy ? qsTr("Add a detail or correction to guide the current reply.") : qsTr("Send directly.")
        case "queue": return qsTr("Send your message separately after the current reply finishes.")
        default: return qsTr("Hermes can hand longer work to a helper while you keep chatting.")
        }
    }

    // Typing in a field, ? is a question mark; anywhere else it shows the shortcuts.
    readonly property bool typing: activeFocusItem !== null && activeFocusItem.hasOwnProperty("cursorPosition")
    function toggleHelp() { help.opened ? help.close() : help.open() }
    // Files dropped on the window go with the next message.
    DropArea {
        objectName: "dropArea"
        anchors.fill: parent
        z: 10
        enabled: backend.ready && !win.editing && !backend.asking
        onEntered: (drag) => { drag.accepted = drag.hasUrls }
        onDropped: (drop) => {
            if (!drop.hasUrls)
                return
            backend.attach(drop.urls)
            drop.accept(Qt.CopyAction)
        }
        Rectangle {
            anchors.fill: parent
            anchors.margins: 12
            visible: parent.containsDrag
            radius: theme.radius
            color: "transparent"
            border.color: theme.accent
            border.width: 2
            Label {
                anchors.centerIn: parent
                text: qsTr("Drop to attach")
                font.pixelSize: 18
                color: theme.accent
            }
        }
    }

    Shortcut { sequence: "Ctrl+/"; onActivated: win.toggleHelp() }
    Shortcut { sequence: "?"; enabled: !win.typing; onActivated: win.toggleHelp() }
    Shortcut {
        objectName: "stopShortcut"
        sequence: "Esc"
        // While a queued message is being edited, Esc ends the edit; Stop waits for that.
        enabled: win.editing || win.finding || (backend.busy && backend.ready) || backend.dictation.active
        onActivated: {
            if (backend.dictation.active)
                backend.dictation.cancel() // Esc throws a dictation away; nothing is typed
            else if (win.finding)
                win.closeFind()
            else if (win.queueEditing)
                win.cancelQueueEdit()
            else if (win.editingKey !== 0)
                win.endMessageEdit()
            else
                backend.stop()
        }
    }
    // The oldest approval, answered from the keyboard. Two hands on purpose, so it isn't pressed by chance.
    Shortcut {
        sequence: "Ctrl+Shift+A"
        enabled: backend.approvals.count > 0
        onActivated: backend.approveOldest()
    }
    Shortcut {
        sequence: "Ctrl+Shift+D"
        enabled: backend.approvals.count > 0
        onActivated: backend.denyOldest()
    }
    // Dictate with Hermes: start, and again to stop and type the words.
    Shortcut {
        objectName: "dictateShortcut"
        sequence: "Ctrl+Shift+S"
        enabled: backend.dictation.active || (backend.ready && !win.editing && backend.memo.phase === "idle")
        onActivated: backend.dictate()
    }
    Shortcut { sequence: "Ctrl+End"; onActivated: { chat.following = true; chat.positionViewAtEnd() } }
    Shortcut { sequence: "Ctrl+Home"; onActivated: { chat.following = false; chat.positionViewAtBeginning() } }
    Shortcut { sequence: "Ctrl+W"; onActivated: win.close() }
    Shortcut { sequence: "Ctrl+L"; onActivated: composer.forceActiveFocus() }
    Shortcut { sequence: "Ctrl+F"; onActivated: win.openFind() }
    Shortcut { sequence: "Ctrl+B"; onActivated: win.toggleSidebar() }
    Shortcut { sequence: "Ctrl+N"; onActivated: backend.newChat() }
    Shortcut { sequence: "Ctrl+I"; enabled: win.connected && win.inspectorRoom; onActivated: backend.inspectorOpen = !backend.inspectorOpen }
    // Back and Forward through the chats you've been in (HQ 2's window tabs).
    Shortcut { sequences: ["Alt+Left", "Ctrl+["]; enabled: backend.windowTabs.canGoBack; onActivated: { win.closePages(); backend.goBack() } }
    Shortcut { sequences: ["Alt+Right", "Ctrl+]"]; enabled: backend.windowTabs.canGoForward; onActivated: { win.closePages(); backend.goForward() } }
    // The next and previous chat tab, round the strip.
    Shortcut { sequences: ["Ctrl+Tab", "Ctrl+PgDown"]; enabled: !win.pageOpen && !win.roomOpen; onActivated: backend.nextChatTab(1) }
    Shortcut { sequences: ["Ctrl+Shift+Tab", "Ctrl+Backtab", "Ctrl+PgUp"]; enabled: !win.pageOpen && !win.roomOpen; onActivated: backend.nextChatTab(-1) }
    Connections {
        target: backend
        function onBotChatsAsked() {
            win.showChats("chats")
        }
    }
    Shortcut {
        objectName: "paletteShortcut"
        sequence: "Ctrl+K"
        onActivated: palette.visible ? palette.close() : palette.open()
    }
    UpdateDialog {}

    CommandPalette {
        id: palette
        onSearchSaid: (text) => {
            win.showChats("chats")
            sessionsPane.searchFor(text)
        }
        onSwitchGateway: gatewayMenu.open()
        onOpenPrompts: win.openPrompts()
    }
    Shortcut {
        objectName: "settingsShortcut"
        sequence: "Ctrl+,"
        onActivated: backend.settings.shown ? backend.settings.hide() : backend.settings.show()
    }
    Shortcut {
        sequence: "Ctrl+G"
        enabled: backend.gateways.length > 1
        onActivated: gatewayMenu.opened ? gatewayMenu.close() : gatewayMenu.open()
    }

    // Right-click a message: copy what you selected, or the whole message, and its actions (HQ's spec
    // 1x-menus, §9, with the Mac's Edit, Rewind to Here and Regenerate). An action that changes the chat
    // waits for the reply to end.
    Menu {
        id: textMenu
        objectName: "textMenu"
        property var target: null
        property var message: ({ key: 0, kind: "", text: "" })
        property bool rewindable: false
        property bool regenerable: false
        property bool reactable: false
        property bool branchable: false
        property bool threadable: false
        onAboutToShow: {
            threadable = backend.canThread(message.key)
            branchable = backend.canBranch(message.key)
            rewindable = backend.canRewind(message.key)
            reactable = backend.canReact(message.key)
            regenerable = message.kind === "assistant" && backend.regenerateKey() === message.key
        }
        MenuItem {
            objectName: "textMenuCopy"
            text: qsTr("Copy")
            enabled: textMenu.target !== null && textMenu.target.selectedText.length > 0
            onTriggered: { if (textMenu.target) textMenu.target.copy() }
        }
        MenuItem {
            objectName: "textMenuSelectAll"
            text: qsTr("Select all")
            enabled: textMenu.target !== null
            onTriggered: { if (textMenu.target) textMenu.target.selectAll() }
        }
        MenuSeparator {}
        MenuItem {
            objectName: "messageCopy"
            // Copy keeps the Markdown, as HQ's does.
            text: qsTr("Copy message")
            enabled: textMenu.message.text.length > 0
            onTriggered: backend.copyText(textMenu.message.text)
        }
        Menu {
            id: reactMenu
            objectName: "messageReact"
            title: qsTr("React")
            enabled: textMenu.reactable
            MenuItem {
                objectName: "react-0"
                text: "❤️"
                onTriggered: backend.react(textMenu.message.key, text)
            }
            MenuItem {
                objectName: "react-1"
                text: "👍"
                onTriggered: backend.react(textMenu.message.key, text)
            }
            MenuItem {
                objectName: "react-2"
                text: "👎"
                onTriggered: backend.react(textMenu.message.key, text)
            }
            MenuItem {
                objectName: "react-3"
                text: "😂"
                onTriggered: backend.react(textMenu.message.key, text)
            }
            MenuItem {
                objectName: "react-4"
                text: "‼️"
                onTriggered: backend.react(textMenu.message.key, text)
            }
            MenuItem {
                objectName: "react-5"
                text: "❓"
                onTriggered: backend.react(textMenu.message.key, text)
            }
        }
        MenuItem {
            objectName: "messageSaveBrain"
            // HQ 2's Save to GBrain: what you selected, or the whole message, to review before it is kept.
            text: qsTr("Save to GBrain…")
            visible: backend.gbrain.available && !win.roomOpen
            height: visible ? implicitHeight : 0
            enabled: textMenu.message.text.trim().length > 0
            onTriggered: gbrainSave.ask(backend.botProfile, textMenu.target && textMenu.target.selectedText.length > 0
                                        ? textMenu.target.selectedText : textMenu.message.text)
        }
        MenuItem {
            objectName: "messageSavePrompt"
            // Your own message, kept in Prompts (HQ's Save as Prompt).
            text: qsTr("Save as Prompt")
            visible: textMenu.message.kind === "user"
            height: visible ? implicitHeight : 0
            enabled: textMenu.message.text.trim().length > 0 && backend.promptLibrary.count >= 0 && !backend.promptLibrary.contains(textMenu.message.text)
            onTriggered: backend.promptLibrary.add("", textMenu.message.text)
        }
        MenuItem {
            objectName: "messageEdit"
            text: qsTr("Edit")
            visible: textMenu.message.kind === "user"
            height: visible ? implicitHeight : 0
            enabled: textMenu.rewindable && !win.editing
            onTriggered: win.editMessage(textMenu.message.key, textMenu.message.text)
        }
        MenuItem {
            objectName: "messageRewind"
            text: qsTr("Rewind to here")
            visible: textMenu.message.kind === "user"
            height: visible ? implicitHeight : 0
            enabled: textMenu.rewindable && !win.editing
            onTriggered: confirm.ask(qsTr("Rewind to here?"),
                                     qsTr("Everything after this message is removed from the chat, and it runs again from here."),
                                     qsTr("Rewind and rerun"), (key => () => backend.rewind(key))(textMenu.message.key))
        }
        MenuItem {
            objectName: "messageThread"
            text: qsTr("Reply in thread")
            enabled: textMenu.threadable && !win.editing
            onTriggered: {
                backend.replyInThread(textMenu.message.key)
                composer.forceActiveFocus()
            }
        }
        MenuItem {
            objectName: "messageBranch"
            text: qsTr("Branch in new chat")
            enabled: textMenu.branchable && !win.editing
            onTriggered: backend.branchFrom(textMenu.message.key)
        }
        MenuItem {
            objectName: "messageShowSteps"
            // After Reply › Hide clears a finished reply's steps; In Header keeps them out of the chat (spec 1x-activity, §10.4-5).
            text: textMenu.message.stepsShown ? qsTr("Hide Steps") : qsTr("Show Steps")
            visible: textMenu.message.kind === "assistant" && (!!textMenu.message.stepsHidden || !!textMenu.message.stepsShown)
            height: visible ? implicitHeight : 0
            onTriggered: {
                if (backend.toolStyle === "header")
                    stepsSheet.show(textMenu.message.key, false)
                else
                    backend.messages.showSteps(textMenu.message.key, !textMenu.message.stepsShown)
            }
        }
        MenuItem {
            objectName: "messageReadAloud"
            text: backend.reader.readingKey === textMenu.message.key && textMenu.message.key !== 0
                  ? qsTr("Stop reading") : qsTr("Read aloud")
            visible: textMenu.message.kind === "assistant"
            height: visible ? implicitHeight : 0
            enabled: textMenu.message.text.length > 0
            onTriggered: backend.readAloud(textMenu.message.key)
        }
        MenuItem {
            objectName: "messageRegenerate"
            text: qsTr("Regenerate")
            visible: textMenu.message.kind === "assistant"
            height: visible ? implicitHeight : 0
            enabled: textMenu.regenerable && !win.editing
            onTriggered: confirm.ask(qsTr("Replace this reply?"),
                                     qsTr("The prompt runs again, and a new reply takes this one's place."),
                                     qsTr("Regenerate"), () => backend.regenerate())
        }
    }
    function showTextMenu(target, message) {
        textMenu.target = target
        textMenu.message = message || { key: 0, kind: "", text: "" }
        textMenu.popup()
    }

    ModelPanel {
        id: modelPanel
        onOpenPrices: modelPricesSheet.open()
        onOpenUsage: usageLimitsSheet.open()
        onOpenPrompts: win.openPrompts()
    }
    ModelPricesSheet { id: modelPricesSheet }
    PromptsSheet {
        id: promptsSheet
        onInsert: (words) => {
            // A prompt joins what the message box holds, after it; nothing is sent.
            composer.text = composer.text.trim().length > 0 ? composer.text.replace(/\s+$/, "") + "\n\n" + words : words
            composer.cursorPosition = composer.length
            composer.forceActiveFocus()
        }
    }
    GBrainSave { id: gbrainSave }
    GBrainAsk {
        id: gbrainAsk
        onAddToDraft: (words) => {
            // The question joins what the message box holds; nothing is sent.
            composer.text = backend.gbrain.questionFor(words, composer.text.replace(/\s+$/, ""))
            composer.cursorPosition = composer.length
            composer.forceActiveFocus()
        }
        onOpenSource: (slug, sourceId) => backend.gbrain.openCitation(backend.botProfile, "#gbrain/" + encodeURIComponent(slug).replace(/%2F/g, "/") + (sourceId.length > 0 ? "?source_id=" + sourceId : ""))
    }
    function openPrompts() {
        promptsSheet.draft = composer.text
        promptsSheet.open()
    }
    UsageLimitsSheet { id: usageLimitsSheet }
    Connections {
        target: backend
        // A command handed back words to finish and send.
        function onPrefill(text) {
            composer.text = text
            composer.cursorPosition = text.length
            composer.forceActiveFocus()
        }
        // Dictated words go where the cursor is, with a space before them when the text there needs one.
        function onDictated(text) {
            const at = composer.cursorPosition
            const before = composer.text.slice(0, at)
            const words = before.length > 0 && !/\s$/.test(before) ? " " + text : text
            composer.insert(at, words)
            composer.cursorPosition = at + words.length
            composer.forceActiveFocus()
        }
        function onPrefillConnectApps(text) {
            composer.text = composer.text.trim().length > 0 ? composer.text + "\n" + text : text
            composer.cursorPosition = composer.text.length
            composer.forceActiveFocus()
        }
        function onModelNeedsConfirming(id, provider, message) {
            confirm.ask(qsTr("Change model?"), message, qsTr("Change model"), () => backend.switchModel(id, provider, true))
        }
    }

    // A yes before something that removes part of the chat.
    Dialog {
        id: confirm
        objectName: "confirm"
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
        anchors.centerIn: Overlay.overlay
        modal: true
        width: Math.min(win.width - 48, 420)
        Label {
            width: parent.width
            text: confirm.body
            wrapMode: Text.Wrap
        }
        footer: DialogButtonBox {
            Button {
                objectName: "confirmCancel"
                text: qsTr("Cancel")
                flat: true
                font.capitalization: Font.MixedCase
                DialogButtonBox.buttonRole: DialogButtonBox.RejectRole
            }
            AccentButton {
                objectName: "confirmYes"
                text: confirm.yes
                DialogButtonBox.buttonRole: DialogButtonBox.AcceptRole
            }
        }
        onAccepted: if (action) action()
    }

    // The chats list, beside the chat when there's room for both, over it when there isn't (Ctrl+B).
    property bool sidebarOpen: width >= 760
    // A group chat is on screen in place of the bot's chat.
    readonly property bool roomOpen: backend.groups.openKey.length > 0
    // So is the Jobs page.
    readonly property bool jobsOpen: backend.jobs.shown
    // And Briefs.
    readonly property bool briefsOpen: backend.briefs.shown
    readonly property bool gbrainOpen: backend.gbrain.shown
    // And the Kanban board.
    readonly property bool kanbanOpen: backend.kanban.shown
    // And Tasks.
    readonly property bool tasksOpen: backend.tasks.shown
    // And Tiles.
    readonly property bool tilesOpen: backend.tiles.shown
    // And Artifacts.
    readonly property bool artifactsOpen: backend.artifacts.shown
    // And Capabilities.
    readonly property bool capabilitiesOpen: backend.capabilities.shown
    // And Settings.
    readonly property bool settingsOpen: backend.settings.shown
    // Watch Browser: a bot's live browser in the main pane.
    readonly property bool watchOpen: backend.browserWatch.open || backend.screen.open
    readonly property bool pageOpen: jobsOpen || briefsOpen || gbrainOpen || kanbanOpen || tasksOpen || tilesOpen || artifactsOpen || capabilitiesOpen || settingsOpen
    readonly property bool sidebarOver: width < 760
    function toggleSidebar() { sidebarOpen = !sidebarOpen }
    // The inspector needs room beside the chat.
    readonly property bool inspectorRoom: width >= 900
    // A message in the chat, by its key, brought into view (the inspector's files, links and steps).
    function showMessageKey(key) {
        const row = backend.messages.rowOfKey(key)
        if (row < 0)
            return
        chat.following = false
        chat.positionViewAtIndex(row, ListView.Center)
    }
    // Every page closes, for the chat.
    function closePages() {
        backend.jobs.hide(); backend.briefs.hide(); backend.gbrain.hide(); backend.kanban.hide(); backend.tasks.hide()
        backend.tiles.hide(); backend.artifacts.hide(); backend.capabilities.hide(); backend.settings.hide()
    }
    // The rail's Bots, Chats or Projects: every page closes, and that panel shows beside the chat.
    function showChats(side) {
        closePages()
        sessionsPane.showSide(side || "bots")
        sidebarOpen = true
    }
    Connections {
        target: backend.groups
        // The composer takes the keyboard when a room opens, not each time the open room updates (a poll, a
        // rename, a new member): that would pull it out of a dialog someone is typing in.
        property string shownKey: ""
        function onOpenChanged() {
            if (backend.groups.openKey === shownKey)
                return
            shownKey = backend.groups.openKey
            // Once the room view shows, which happens after this signal.
            if (shownKey.length > 0)
                Qt.callLater(() => { if (win.roomOpen) roomView.focusComposer() })
        }
    }
    Connections {
        target: backend
        // Another chat: what was being edited or found was this one's.
        function onChatChanged() {
            if (win.editingKey !== 0)
                win.endMessageEdit()
            if (win.finding)
                win.closeFind()
        }
        function onChatListRequested() {
            win.showChats("chats")
            sessionsPane.focusSearch()
        }
    }

    Item {
        anchors.fill: parent
        LayoutMirroring.enabled: win.rightToLeft
        LayoutMirroring.childrenInherit: true

        // HQ's rail, always there; the chats beside it while no page is open.
        WorkspaceRail {
            id: rail
            z: 6
            anchors.top: parent.top
            anchors.bottom: parent.bottom
            anchors.left: parent.left
            width: implicitWidth
            side: sessionsPane.side
            onSideAsked: key => win.showChats(key)
            onOpened: {
                if (win.sidebarOver)
                    win.sidebarOpen = false
                composer.forceActiveFocus()
            }
        }

        SessionsPane {
            id: sessionsPane
            visible: win.sidebarOpen && !win.pageOpen
            z: win.sidebarOver ? 5 : 0
            width: Math.min(300, win.width - 40 - rail.width)
            anchors.top: parent.top
            anchors.bottom: parent.bottom
            anchors.left: rail.right
            onOpened: {
                if (win.sidebarOver)
                    win.sidebarOpen = false
                composer.forceActiveFocus()
            }
            onDeleteAsked: (profile, sessionId, title) => confirm.ask(qsTr("Delete “%1”?").arg(title),
                qsTr("The chat and everything in it are deleted from your gateway. This can't be undone."),
                qsTr("Delete"), () => backend.deleteSession(profile, sessionId))
            onGroupDeleteAsked: (roomKey, name) => confirm.ask(qsTr("Delete “%1”?").arg(name),
                qsTr("The group chat is deleted from your gateway for every device, with everything said in it. This can't be undone."),
                qsTr("Delete"), () => backend.groups.remove(roomKey))
        }

        // HQ's inspector, on the right of the chat.
        InspectorPane {
            id: inspector
            visible: backend.inspectorOpen && win.inspectorRoom && win.connected && !win.pageOpen && !win.roomOpen && !win.watchOpen
            width: 300
            anchors.top: parent.top
            anchors.bottom: parent.bottom
            anchors.right: parent.right
            onShowMessage: key => win.showMessageKey(key)
            onChatsAsked: win.showChats("chats")
        }

        ColumnLayout {
            anchors.fill: parent
            anchors.margins: 16
            anchors.rightMargin: inspector.visible ? inspector.width + 16 : 16
            anchors.leftMargin: rail.width + (sessionsPane.visible && !win.sidebarOver ? sessionsPane.width + 16 : 16)
            spacing: 12

            // HQ 2's window tabs across the top: every chat you opened, Back and Forward.
            WindowTabsBar {
                Layout.fillWidth: true
                Layout.topMargin: -8
                visible: win.connected && backend.windowTabs.count > 0
                onOpening: win.closePages()
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 12

                Button {
                    objectName: "sessionsButton"
                    flat: true
                    focusPolicy: Qt.NoFocus
                    text: "☰"
                    font.pixelSize: 18
                    Accessible.name: qsTr("Chats")
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Show or hide your chats (Ctrl+B)")
                    onClicked: win.toggleSidebar()
                }
                // A group chat's bots, side by side.
                Row {
                    objectName: "roomFaces"
                    visible: win.roomOpen && !win.pageOpen
                    spacing: -8
                    Repeater {
                        model: backend.groups.openFaces
                        delegate: Image {
                            required property string modelData
                            width: 28
                            height: 28
                            sourceSize: Qt.size(56, 56)
                            source: modelData + (theme.light ? "" : "&dark=1")
                        }
                    }
                }
                Image {
                    objectName: "headerHead"
                    visible: !win.roomOpen && !win.pageOpen && backend.botName.length > 0
                    Layout.preferredWidth: 28
                    Layout.preferredHeight: 28
                    sourceSize: Qt.size(56, 56)
                    source: backend.botName.length > 0 ? backend.botHead + (theme.light ? "" : "&dark=1") : ""
                }
                Label {
                    objectName: "botName"
                    text: win.settingsOpen ? ({"diagnostics": qsTr("Diagnostics"), "status": qsTr("Status & Maintenance"), "usage": qsTr("Usage"), "spawn": qsTr("Spawn Tree"), "profiles": qsTr("Bot Profiles"), "providers": qsTr("Providers"), "subagents": qsTr("Subagents"), "passwords": qsTr("Passwords"), "webhooks": qsTr("Webhooks"), "messaging": qsTr("Messaging"), "voice": qsTr("Voice"), "device": qsTr("Device Access"), "starmap": qsTr("Star Map"), "import": qsTr("Import Sessions"), "files": qsTr("Files"), "review": backend.settings.fromChat ? qsTr("Changes") : qsTr("Review"), "terminal": qsTr("Terminal")}[backend.settings.section] || qsTr("Settings")) : win.watchOpen ? (backend.screen.open ? backend.screen.title : qsTr("Watch Browser")) : win.capabilitiesOpen ? (backend.capabilities.tab === "connect" ? backend.connectApps.pageTitle : qsTr("Capabilities")) : win.artifactsOpen ? qsTr("Artifacts") : win.kanbanOpen ? qsTr("Kanban") : win.tasksOpen ? qsTr("Tasks") : win.tilesOpen ? qsTr("Tiles") : win.jobsOpen ? (backend.jobs.inboxShown ? qsTr("Inbox") : qsTr("Jobs")) : win.briefsOpen ? qsTr("Briefs") : win.gbrainOpen ? qsTr("GBrain") : win.roomOpen ? backend.groups.openName : backend.botName.length > 0 ? backend.botName : "Lookout"
                    font.pixelSize: 20
                    font.bold: true
                }
                Button {
                    objectName: "roomInfoButton"
                    visible: win.roomOpen && !win.pageOpen
                    flat: true
                    focusPolicy: Qt.NoFocus
                    text: "ⓘ"
                    Accessible.name: qsTr("Group info")
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Group info")
                    onClicked: roomView.showInfo()
                }
                // A chat besides the bot's own goes by its name.
                Label {
                    objectName: "chatTitle"
                    visible: !win.roomOpen && !win.pageOpen && !win.watchOpen && backend.chatTitle.length > 0
                    Layout.maximumWidth: 260
                    text: "· " + backend.chatTitle
                    font.pixelSize: 20
                    elide: Text.ElideRight
                }
                Rectangle {
                    width: 10
                    height: 10
                    radius: 5
                    color: win.connected ? theme.colors.green
                         : backend.status === "sign-in-failed" || backend.status === "no-password" ? theme.colors.red
                         : theme.colors.muted
                }
                // In Header (spec 1x-activity, §10.4): the step under way, which opens the reply's Steps.
                ItemDelegate {
                    objectName: "headerStep"
                    visible: !win.roomOpen && !win.pageOpen && !win.watchOpen && backend.toolStyle === "header"
                             && (backend.liveStep.words || "").length > 0
                    Layout.maximumWidth: 320
                    padding: 2
                    text: (backend.liveStep.words || "") + "  ›"
                    palette.buttonText: theme.colors.muted
                    background: null
                    onClicked: stepsSheet.show(backend.messages.streamingKey(), true)
                }
                // What the open chat's bot is doing outside its chat (spec 3x-presence).
                Label {
                    objectName: "chatPresence"
                    visible: !win.roomOpen && !win.pageOpen && !win.watchOpen && backend.presenceText.length > 0
                    text: backend.presenceText
                    color: theme.accent
                    font.bold: true
                    elide: Text.ElideRight
                }
                Label {
                    objectName: "status"
                    Layout.fillWidth: true
                    text: win.statusText()
                    color: theme.colors.muted
                    elide: Text.ElideRight
                }
                // The model the next reply uses, and its reasoning: a press opens the models.
                Button {
                    id: modelButton
                    objectName: "modelButton"
                    visible: !win.roomOpen && !win.pageOpen && !win.watchOpen && backend.model.length > 0
                    flat: true
                    focusPolicy: Qt.NoFocus
                    font.capitalization: Font.MixedCase
                    // Read again when the models come in, which is when the catalog knows more.
                    readonly property var can: { backend.models; return backend.modelCapabilities(backend.model, backend.modelProvider) }
                    text: backend.modelName + (can.reasoning !== false
                          ? " · " + modelPanel.effortName(backend.reasoningEffort.length > 0 ? backend.reasoningEffort : "medium")
                          : "") + (backend.fast ? " · " + qsTr("Fast") : "") + "  ▾"
                    onClicked: modelPanel.open()
                }
                // With more than one gateway saved, the one in use opens a menu of the others.
                Button {
                    id: gatewaySwitcher
                    objectName: "gatewaySwitcher"
                    visible: backend.gateways.length > 1
                    text: backend.gatewayName + "  ▾"
                    font.capitalization: Font.MixedCase
                    flat: true
                    onClicked: gatewayMenu.open()

                    Menu {
                        id: gatewayMenu
                        objectName: "gatewayMenu"
                        x: gatewaySwitcher.width - width
                        y: gatewaySwitcher.height
                        background: Rectangle {
                            implicitWidth: 200
                            color: theme.background
                            border.color: theme.colors.selection
                            radius: theme.radius
                        }

                        Instantiator {
                            model: backend.gateways
                            delegate: MenuItem {
                                required property string modelData
                                objectName: "gateway-" + modelData
                                text: modelData
                                checkable: true
                                checked: modelData === backend.gatewayName
                                onTriggered: backend.use(modelData)
                            }
                            onObjectAdded: (index, object) => gatewayMenu.insertItem(index, object)
                            onObjectRemoved: (index, object) => gatewayMenu.removeItem(object)
                        }
                    }
                }
                ToolButton {
                    objectName: "inspectorButton"
                    visible: win.connected && win.inspectorRoom && !win.pageOpen && !win.roomOpen && !win.watchOpen
                    focusPolicy: Qt.NoFocus
                    checkable: true
                    checked: backend.inspectorOpen
                    icon.source: theme.icon("panel-right", checked ? theme.accent : theme.foreground)
                    icon.width: 18
                    icon.height: 18
                    Accessible.name: qsTr("Details")
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Show or hide the details (Ctrl+I)")
                    onClicked: backend.inspectorOpen = !backend.inspectorOpen
                }
                Button {
                    objectName: "retryButton"
                    // The offline screen has its own Try Again.
                    visible: !offline.shown && (backend.status === "sign-in-failed" || backend.status === "unreachable"
                                                || backend.status === "no-password")
                    text: qsTr("Try again")
                    flat: true
                    onClicked: backend.reconnect()
                }
            }

            ChatTabsBar {
                Layout.fillWidth: true
                visible: win.connected && backend.chatTabs.shown && !win.roomOpen && !win.pageOpen && !win.watchOpen
            }

            // What waits on you comes first.
            Repeater {
                objectName: "approvals"
                model: backend.approvals
                delegate: Rectangle {
                    id: card
                    required property int number
                    required property string command
                    required property string description
                    required property string gateway
                    required property bool allowSession
                    required property bool allowAlways
                    objectName: "approval-" + number
                    Layout.fillWidth: true
                    implicitHeight: cardColumn.implicitHeight + 24
                    radius: theme.radius
                    color: theme.colors.selection
                    border.color: theme.accent

                    ColumnLayout {
                        id: cardColumn
                        anchors.fill: parent
                        anchors.margins: 12
                        spacing: 8

                        Label {
                            text: description.length > 0
                                  ? qsTr("Approval %1: %2").arg(number).arg(description)
                                  : qsTr("Approval %1").arg(number)
                            font.bold: true
                        }
                        // One of the other saved gateways asked, not the one in the window.
                        Label {
                            objectName: "approvalFrom-" + card.number
                            visible: card.gateway.length > 0 && card.gateway !== backend.gatewayName
                            text: qsTr("From %1").arg(card.gateway)
                            color: theme.colors.muted
                        }
                        Label {
                            Layout.fillWidth: true
                            text: command
                            font.family: "monospace"
                            wrapMode: Text.WrapAnywhere
                            textFormat: Text.PlainText
                        }
                        RowLayout {
                            spacing: 8
                            Button {
                                id: approveButton
                                objectName: "approve-" + card.number
                                text: qsTr("Approve once")
                                highlighted: true
                                enabled: win.connected
                                onClicked: backend.approve(card.number)
                                // Drawn here, so it reads the same on every Qt and theme.
                                background: Rectangle {
                                    implicitWidth: 96
                                    implicitHeight: 36
                                    radius: theme.radius
                                    color: approveButton.down ? Qt.darker(theme.accent, 1.2)
                                         : approveButton.hovered ? Qt.lighter(theme.accent, 1.1) : theme.accent
                                    opacity: approveButton.enabled ? 1 : 0.4
                                }
                                contentItem: Label {
                                    text: approveButton.text
                                    font: approveButton.font
                                    color: theme.accentForeground
                                    horizontalAlignment: Text.AlignHCenter
                                    verticalAlignment: Text.AlignVCenter
                                }
                            }
                            // HQ's other answers, each only when the gateway offers it.
                            Button {
                                objectName: "approveChat-" + card.number
                                visible: card.allowSession
                                flat: true
                                font.capitalization: Font.MixedCase
                                text: qsTr("Allow for This Chat")
                                enabled: win.connected
                                onClicked: backend.approveForChat(card.number)
                            }
                            Button {
                                objectName: "approveAlways-" + card.number
                                visible: card.allowAlways
                                flat: true
                                font.capitalization: Font.MixedCase
                                text: qsTr("Always Allow…")
                                enabled: win.connected
                                // A rule that lasts is asked about first, with what it lets through.
                                onClicked: confirm.ask(qsTr("Always Allow This Command?"),
                                                       qsTr("%1 won’t ask again before running commands that match “%2”, in this chat or any other, from now on.\n\n%3")
                                                           .arg(backend.botName).arg(card.description.length > 0 ? card.description : card.command).arg(card.command),
                                                       qsTr("Always Allow"), () => backend.approveAlways(card.number))
                            }
                            Button {
                                id: denyButton
                                objectName: "deny-" + card.number
                                text: qsTr("Deny")
                                font.capitalization: Font.MixedCase
                                enabled: win.connected
                                onClicked: backend.deny(card.number)
                                background: Rectangle {
                                    implicitWidth: 96
                                    implicitHeight: 36
                                    radius: theme.radius
                                    color: denyButton.down || denyButton.hovered ? theme.background : "transparent"
                                    border.color: theme.colors.muted
                                    opacity: denyButton.enabled ? 1 : 0.4
                                }
                            }
                        }
                    }
                }
            }

            // The bot's chat; a group chat on screen takes its place.
            ColumnLayout {
                id: chatColumn
                Layout.fillWidth: true
                Layout.fillHeight: true
                visible: !win.roomOpen && !win.pageOpen && !win.watchOpen
                spacing: 12

                RowLayout {
                    objectName: "findBar"
                    Layout.fillWidth: true
                    visible: win.finding
                    spacing: 8
                    TextField {
                        id: findField
                        objectName: "findField"
                        Layout.fillWidth: true
                        placeholderText: qsTr("Find in chat")
                        onTextChanged: {
                            win.findQuery = text
                            win.runFind(false)
                        }
                        Keys.onReturnPressed: (event) => win.stepFind(event.modifiers & Qt.ShiftModifier ? -1 : 1)
                        Keys.onEnterPressed: (event) => win.stepFind(event.modifiers & Qt.ShiftModifier ? -1 : 1)
                        Keys.onUpPressed: win.stepFind(-1)
                        Keys.onDownPressed: win.stepFind(1)
                    }
                    Label {
                        objectName: "findCount"
                        color: theme.colors.muted
                        text: win.findMatches.length > 0 ? qsTr("%1 of %2").arg(win.findIndex + 1).arg(win.findMatches.length)
                            : win.findQuery.trim().length > 0 ? qsTr("No matches") : ""
                    }
                    Button {
                        objectName: "findPrevious"
                        flat: true
                        focusPolicy: Qt.NoFocus
                        text: "↑"
                        Accessible.name: qsTr("Previous match")
                        enabled: win.findMatches.length > 1
                        onClicked: win.stepFind(-1)
                    }
                    Button {
                        objectName: "findNext"
                        flat: true
                        focusPolicy: Qt.NoFocus
                        text: "↓"
                        Accessible.name: qsTr("Next match")
                        enabled: win.findMatches.length > 1
                        onClicked: win.stepFind(1)
                    }
                    Button {
                        objectName: "findDone"
                        flat: true
                        focusPolicy: Qt.NoFocus
                        font.capitalization: Font.MixedCase
                        text: qsTr("Done")
                        onClicked: win.closeFind()
                    }
                    // The chat moving on, a reply streaming in or older messages coming in above, keeps the find current.
                    Connections {
                        target: backend.messages
                        enabled: win.finding
                        function onCountChanged() { Qt.callLater(win.runFind, true) }
                    }
                }

                ListView {
                    id: chat
                    objectName: "chat"
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    clip: true
                    spacing: 10
                    model: backend.messages
                    // Follows new messages while you're at the end; scrolled up, it stays where you are.
                    property bool following: true
                    onCountChanged: if (following) Qt.callLater(positionViewAtEnd)
                    onMovementEnded: following = atYEnd
                    // At the top, the page before it is read and put above (spec 03, §5).
                    function readOlder() {
                        if (count > 0 && backend.hasOlder && !backend.loadingOlder && (atYBeginning || contentHeight <= height))
                            backend.loadOlder()
                    }
                    onAtYBeginningChanged: readOlder()
                    onContentHeightChanged: Qt.callLater(readOlder)
                    Connections {
                        target: backend
                        function onOlderChanged() { Qt.callLater(chat.readOlder) }
                    }
                    header: Label {
                        width: chat.width
                        height: backend.loadingOlder ? implicitHeight + 12 : 0
                        visible: backend.loadingOlder
                        horizontalAlignment: Text.AlignHCenter
                        color: theme.colors.muted
                        text: qsTr("Loading earlier messages…")
                    }

                    delegate: Item {
                        id: row
                        required property int index
                        required property int key
                        required property string kind
                        required property string text
                        required property string markdown
                        required property bool streaming
                        // A reply with tool steps or thoughts, in pieces: its words with the steps between them.
                        required property var parts
                        // Steps After Reply › Hide cleared or In Header keeps out (Show Steps), and ones brought back.
                        required property bool stepsHidden
                        required property bool stepsShown
                        required property var stepLines
                        // Tapbacks, one chip per emoji: {emoji, count, mine}.
                        required property var reactions
                        // Photos and files it carried: {kind, name, path, local, url}.
                        required property var attachments
                        required property string sideBody
                        required property bool sideOpen
                        required property string sideMarkdown
                        // A voice memo you sent: {path, transcript, state, rest, title}, or empty.
                        required property var memo
                        readonly property bool hasMemo: memo.path !== undefined
                        // A live voice chat's transcript: {title, words}, or empty.
                        required property var voiceChat
                        readonly property bool hasVoiceChat: voiceChat.title !== undefined
                        // The bot's NO_REPLY to that transcript, which draws nothing.
                        required property bool quiet
                        visible: !quiet
                        // A /btw or /bg result: one line that opens on its answer.
                        readonly property bool sideResult: kind === "btw" || kind === "background" || kind === "cron"
                        property bool sideToggled: false
                        property bool sideToggledValue: false
                        readonly property bool sideExpanded: sideToggled ? sideToggledValue : sideOpen
                        // Markdown tables in a reply, for the Expand buttons and Table sheet.
                        readonly property var tables: kind === "assistant" && markdown.length > 0 ? backend.markdownTables(markdown) : []
                        readonly property bool stepped: parts.length > 0
                        readonly property bool hasMedia: attachments.length > 0 || hasMemo || hasVoiceChat
                        readonly property Item mediaItem: hasMemo ? memoCard : hasVoiceChat ? voiceCard : media
                        // A message that was only photos, files, a memo or a voice chat has no words to draw.
                        readonly property bool bare: hasMedia && kind === "user"
                                                     && (hasMemo ? (memo.rest || "").length === 0 : hasVoiceChat || text.length === 0)
                        width: chat.width
                        // Threads hanging under it (spec 3x-threads), read again whenever one changes.
                        readonly property var threads: { backend.threadsVersion; return backend.threadsAt(key) }
                        implicitHeight: quiet ? 0 : sideResult ? sideCard.height
                                        : (hasMedia ? mediaItem.height + 4 : 0) + (bare ? 0 : bubble.height)
                                          + (reactions.length > 0 ? chips.height + 4 : 0)
                                          + (threads.length > 0 ? threadBox.height + 6 : 0)

                        Column {
                            id: threadBox
                            objectName: "threads-" + row.index
                            visible: row.threads.length > 0
                            anchors.top: row.reactions.length > 0 ? chips.bottom : row.bare ? media.bottom : bubble.bottom
                            anchors.topMargin: 6
                            anchors.left: parent.left
                            anchors.right: parent.right
                            spacing: 4
                            Repeater {
                                model: row.threads
                                delegate: Loader {
                                    id: threadItem
                                    required property var modelData
                                    required property int index
                                    objectName: "thread-" + row.index + "-" + index
                                    width: threadBox.width
                                    sourceComponent: modelData.folded ? foldedThread : openThread
                                    // A press on either opens the thread's own chat.
                                    TapHandler { onTapped: backend.openThread(threadItem.modelData.key) }
                                    HoverHandler { cursorShape: Qt.PointingHandCursor }
                                    Component {
                                        id: foldedThread
                                        Label {
                                            horizontalAlignment: Text.AlignHCenter
                                            color: theme.colors.muted
                                            text: threadItem.modelData.name + " · " + qsTr("%n messages", "", threadItem.modelData.count) + " ›"
                                            elide: Text.ElideRight
                                        }
                                    }
                                    Component {
                                        id: openThread
                                        Item {
                                            implicitHeight: threadCard.implicitHeight
                                            // A line in the bot's colour beside its last exchange.
                                            Rectangle {
                                                width: 2
                                                height: parent.height
                                                radius: 1
                                                color: theme.accent
                                                x: 8
                                            }
                                            ColumnLayout {
                                                id: threadCard
                                                x: 20
                                                width: Math.min(parent.width - 20, row.width * 0.8)
                                                spacing: 4
                                                Label {
                                                    text: "🧵 " + threadItem.modelData.name + (threadItem.modelData.count > 2
                                                          ? " · " + qsTr("%n messages", "", threadItem.modelData.count) : "") + "  ›"
                                                    color: theme.colors.muted
                                                    font.pixelSize: 12
                                                    font.bold: true
                                                    elide: Text.ElideRight
                                                    Layout.fillWidth: true
                                                }
                                                Label {
                                                    Layout.alignment: Qt.AlignRight
                                                    Layout.maximumWidth: threadCard.width
                                                    padding: 6
                                                    text: threadItem.modelData.user
                                                    wrapMode: Text.Wrap
                                                    maximumLineCount: 3
                                                    elide: Text.ElideRight
                                                    background: Rectangle { color: theme.colors.selection; radius: theme.radius }
                                                }
                                                Label {
                                                    Layout.fillWidth: true
                                                    text: threadItem.modelData.reply.length > 0 ? threadItem.modelData.reply
                                                          : qsTr("%1 is thinking…").arg(backend.botName)
                                                    color: threadItem.modelData.reply.length > 0 ? theme.foreground : theme.colors.muted
                                                    textFormat: Text.PlainText
                                                    wrapMode: Text.Wrap
                                                    maximumLineCount: 6
                                                    elide: Text.ElideRight
                                                }
                                            }
                                        }
                                    }
                                }
                            }
                        }

                        Rectangle {
                            id: sideCard
                            objectName: "side-" + row.index
                            visible: row.sideResult
                            width: row.width * 0.8
                            height: sideColumn.implicitHeight + 16
                            radius: theme.radius
                            color: "transparent"
                            border.color: theme.colors.selection
                            ColumnLayout {
                                id: sideColumn
                                anchors.fill: parent
                                anchors.margins: 8
                                spacing: 4
                                ItemDelegate {
                                    id: sideHeader
                                    objectName: "sideHeader-" + row.index
                                    Layout.fillWidth: true
                                    padding: 2
                                    leftPadding: 0
                                    onClicked: {
                                        row.sideToggledValue = !row.sideExpanded
                                        row.sideToggled = true
                                    }
                                    contentItem: RowLayout {
                                        spacing: 6
                                        Label {
                                            text: row.kind === "btw" ? "💬" : row.kind === "cron" ? "🕒" : "⏳"
                                            color: theme.colors.muted
                                        }
                                        Label {
                                            Layout.fillWidth: true
                                            text: row.text
                                            font.bold: true
                                            wrapMode: Text.Wrap
                                            textFormat: Text.PlainText
                                        }
                                        Label {
                                            text: row.sideExpanded ? "▾" : "▸"
                                            color: theme.colors.muted
                                        }
                                    }
                                }
                                TextEdit {
                                    id: sideBodyEdit
                                    objectName: "sideBody-" + row.index
                                    visible: row.sideExpanded
                                    Layout.fillWidth: true
                                    text: row.sideMarkdown
                                    textFormat: TextEdit.MarkdownText
                                    wrapMode: TextEdit.Wrap
                                    readOnly: true
                                    selectByMouse: true
                                    color: theme.foreground
                                    onTextChanged: if (row.sideResult) Qt.callLater(() => { if (typeof theme !== "undefined") theme.styleReply(sideBodyEdit.textDocument) })
                                    Component.onCompleted: if (row.sideResult) theme.styleReply(sideBodyEdit.textDocument)
                                }
                            }
                        }

                        MemoCard {
                            id: memoCard
                            name: "memo-" + row.index
                            visible: row.hasMemo
                            memo: row.hasMemo ? row.memo : ({})
                            pending: row.rowId === 0
                            anchors.top: parent.top
                            anchors.right: parent.right
                            width: Math.min(360, row.width * 0.8)
                        }
                        VoiceChatCard {
                            id: voiceCard
                            name: "voiceChat-" + row.index
                            visible: row.hasVoiceChat
                            record: row.hasVoiceChat ? row.voiceChat : ({})
                            anchors.top: parent.top
                            anchors.right: parent.right
                            width: Math.min(360, row.width * 0.8)
                        }
                        AttachmentList {
                            id: media
                            name: "attachments-" + row.index
                            visible: row.hasMedia && !row.hasMemo && !row.hasVoiceChat
                            items: row.attachments
                            mine: row.kind === "user"
                            anchors.top: parent.top
                            anchors.right: mine ? parent.right : undefined
                            anchors.left: mine ? undefined : parent.left
                            width: row.width * 0.8
                        }

                        Flow {
                            id: chips
                            objectName: "reactions-" + row.index
                            visible: row.reactions.length > 0
                            anchors.top: row.bare ? row.mediaItem.bottom : bubble.bottom
                            anchors.topMargin: 4
                            anchors.right: bubble.mine ? bubble.right : undefined
                            anchors.left: bubble.mine ? undefined : bubble.left
                            spacing: 4
                            Repeater {
                                model: row.reactions
                                delegate: Rectangle {
                                    required property var modelData
                                    implicitWidth: chipLabel.implicitWidth + 12
                                    implicitHeight: chipLabel.implicitHeight + 4
                                    radius: height / 2
                                    color: theme.colors.selection
                                    // Yours has the accent round it; pressing a chip makes it yours, or takes yours off.
                                    border.color: modelData.mine ? theme.accent : "transparent"
                                    Label {
                                        id: chipLabel
                                        anchors.centerIn: parent
                                        text: modelData.count > 1 ? modelData.emoji + " " + modelData.count : modelData.emoji
                                    }
                                    TapHandler { onTapped: backend.react(row.key, modelData.emoji) }
                                }
                            }
                        }

                        Rectangle {
                            id: bubble
                            readonly property bool mine: row.kind === "user"
                            readonly property bool notice: row.kind === "notice"
                            visible: !row.bare && !row.sideResult
                            anchors.top: row.hasMedia ? row.mediaItem.bottom : parent.top
                            anchors.topMargin: row.hasMedia ? 4 : 0
                            anchors.right: mine ? parent.right : undefined
                            anchors.left: mine || notice ? undefined : parent.left
                            anchors.horizontalCenter: notice ? parent.horizontalCenter : undefined
                            width: row.stepped ? row.width * 0.8 : Math.min(body.implicitWidth + 24, row.width * 0.8)
                            height: (row.stepped ? pieces.implicitHeight : body.implicitHeight) + 16
                                    + (row.tables.length > 0 ? 28 : 0)
                            radius: theme.radius
                            color: mine ? theme.colors.selection : "transparent"
                            // A command's answer sits in a box of its own, apart from what the bot said.
                            border.color: row.kind === "error" ? theme.colors.red : row.kind === "slash" ? theme.colors.selection : "transparent"

                            // The reply being read aloud has a bar at its edge, which doesn't move anything.
                            Rectangle {
                                id: readingBar
                                objectName: "readingBar-" + row.index
                                visible: backend.reader.readingKey === row.key && row.key !== 0
                                width: 3
                                radius: 1.5
                                anchors.top: parent.top
                                anchors.bottom: parent.bottom
                                anchors.left: parent.left
                                color: theme.accent
                                SequentialAnimation on opacity {
                                    running: readingBar.visible
                                    loops: Animation.Infinite
                                    NumberAnimation { from: 1; to: 0.55; duration: 700 }
                                    NumberAnimation { from: 0.55; to: 1; duration: 700 }
                                }
                            }

                            ColumnLayout {
                                id: pieces
                                visible: row.stepped
                                anchors.fill: parent
                                anchors.margins: 8
                                anchors.leftMargin: 12
                                anchors.rightMargin: 12
                                anchors.bottomMargin: row.tables.length > 0 ? 36 : 8
                                spacing: 4
                                Repeater {
                                    model: row.stepped ? row.parts : []
                                    delegate: Loader {
                                        id: piece
                                        required property var modelData
                                        required property int index
                                        Layout.fillWidth: true
                                        sourceComponent: modelData.kind === "text" ? replyPiece
                                                       : modelData.kind === "shopping"
                                                         ? (modelData.card.kind === "flights" || modelData.card.kind === "hotels" ? travelPiece
                                                            : modelData.card.kind === "draft" ? draftPiece
                                                            : modelData.card.kind === "ask" ? askPiece : shoppingPiece)
                                                         : modelData.kind === "bubbles" ? bubblesPiece
                                                         : stepPiece
                                        Component {
                                            id: bubblesPiece
                                            ToolBubbles {
                                                part: piece.modelData
                                                name: "bubbles-" + row.index + "-" + piece.index
                                                onOpenStep: step => stepDetails.show(step)
                                            }
                                        }
                                        Component {
                                            id: shoppingPiece
                                            ShoppingCard {
                                                card: piece.modelData.card
                                                name: "shopping-" + row.index + "-" + piece.index
                                            }
                                        }
                                        Component {
                                            id: askPiece
                                            AskCard {
                                                card: piece.modelData.card
                                                name: "ask-" + row.index + "-" + piece.index
                                            }
                                        }
                                        Component {
                                            id: draftPiece
                                            DraftCard {
                                                card: piece.modelData.card
                                                name: "draft-" + row.index + "-" + piece.index
                                            }
                                        }
                                        Component {
                                            id: travelPiece
                                            TravelCard {
                                                card: piece.modelData.card
                                                name: "travel-" + row.index + "-" + piece.index
                                            }
                                        }
                                        Component {
                                            id: stepPiece
                                            StepRun {
                                                part: piece.modelData
                                                name: "steps-" + row.index + "-" + piece.index
                                                onOpenStep: step => stepDetails.show(step)
                                            }
                                        }
                                        Component {
                                            id: replyPiece
                                            TextEdit {
                                                id: words
                                                readonly property int findStart: win.findCurrent && win.findCurrent.row === row.index
                                                                                && win.findCurrent.piece === piece.index ? win.findCurrent.start : -1
                                                readonly property string findQuery: win.finding ? win.findQuery : ""
                                                function paintFind() {
                                                    backend.highlightFind(textDocument, findQuery, findStart, win.findColor, win.findCurrentColor)
                                                }
                                                onFindStartChanged: paintFind()
                                                onFindQueryChanged: paintFind()
                                                text: piece.modelData.markdown
                                                textFormat: TextEdit.MarkdownText
                                                wrapMode: TextEdit.Wrap
                                                readOnly: true
                                                selectByMouse: true
                                                selectByKeyboard: true
                                                color: theme.foreground
                                                selectionColor: theme.accent
                                                selectedTextColor: theme.accentForeground
                                                font: win.font
                                                onTextChanged: Qt.callLater(() => { if (typeof theme !== "undefined") theme.styleReply(words.textDocument) })
                                                Component.onCompleted: {
                                                    theme.styleReply(words.textDocument)
                                                    paintFind()
                                                }
                                                Connections {
                                                    target: theme
                                                    function onChanged() { theme.styleReply(words.textDocument) }
                                                }
                                                onLinkActivated: link => {
                                                    if (backend.gbrain.isCitation(link))
                                                        backend.gbrain.openCitation(backend.botProfile, link)
                                                    else if (/^https?:\/\//i.test(link))
                                                        backend.browser.openLink(link)
                                                }
                                                HoverHandler {
                                                    enabled: words.hoveredLink.length > 0
                                                    cursorShape: Qt.PointingHandCursor
                                                }
                                                TapHandler {
                                                    acceptedButtons: Qt.RightButton
                                                    onTapped: win.showTextMenu(words, { key: row.key, kind: row.kind, text: row.text, stepsHidden: row.stepsHidden,
                                                                                         stepsShown: row.stepsShown, stepLines: row.stepLines })
                                                }
                                            }
                                        }
                                    }
                                }
                            }

                            // Selectable, so a reply can be copied out (O2).
                            TextEdit {
                                id: body
                                visible: !row.stepped
                                readonly property int findStart: win.findCurrent && win.findCurrent.row === row.index
                                                                && win.findCurrent.piece === -1 ? win.findCurrent.start : -1
                                readonly property string findQuery: win.finding && (row.kind === "user" || row.kind === "assistant") ? win.findQuery : ""
                                function paintFind() {
                                    backend.highlightFind(textDocument, findQuery, findStart, win.findColor, win.findCurrentColor)
                                }
                                onFindStartChanged: paintFind()
                                onFindQueryChanged: paintFind()
                                anchors.fill: parent
                                anchors.margins: 8
                                anchors.leftMargin: 12
                                anchors.rightMargin: 12
                                anchors.bottomMargin: row.tables.length > 0 ? 36 : 8
                                // Replies are Markdown, drawn by Qt's GitHub-flavoured renderer; what you typed stays as typed.
                                readonly property bool rich: row.kind === "assistant" && row.text.length > 0
                                text: rich ? row.markdown : row.hasMemo ? (row.memo.rest || "") : (row.text.length > 0 ? row.text : (row.streaming ? "…" : ""))
                                textFormat: rich ? TextEdit.MarkdownText : TextEdit.PlainText
                                wrapMode: TextEdit.Wrap
                                readOnly: true
                                selectByMouse: true
                                selectByKeyboard: true
                                color: row.kind === "error" ? theme.colors.red
                                     : bubble.notice ? theme.colors.muted : theme.foreground
                                horizontalAlignment: bubble.notice ? TextEdit.AlignHCenter : TextEdit.AlignLeft
                                // Links in a reply open in your browser; nothing else is followed.
                                onTextChanged: if (rich) Qt.callLater(() => { if (typeof theme !== "undefined") theme.styleReply(body.textDocument) })
                                Component.onCompleted: {
                                    if (rich)
                                        theme.styleReply(body.textDocument)
                                    paintFind()
                                }
                                Connections {
                                    target: theme
                                    function onChanged() { if (body.rich) theme.styleReply(body.textDocument) }
                                }
                                onLinkActivated: link => {
                                    if (backend.gbrain.isCitation(link))
                                        backend.gbrain.openCitation(backend.botProfile, link)
                                    else if (/^https?:\/\//i.test(link))
                                        backend.browser.openLink(link)
                                }
                                HoverHandler {
                                    enabled: body.hoveredLink.length > 0
                                    cursorShape: Qt.PointingHandCursor
                                }
                                TapHandler {
                                    acceptedButtons: Qt.RightButton
                                    onTapped: win.showTextMenu(body, { key: row.key, kind: row.kind, text: row.text, stepsHidden: row.stepsHidden,
                                                                                   stepsShown: row.stepsShown, stepLines: row.stepLines })
                                }
                                selectionColor: theme.accent
                                selectedTextColor: theme.accentForeground
                                // A command's answer is set as the gateway wrote it, in columns.
                                font: row.kind === "slash" ? win.monoFont : win.font
                            }

                            // A table opens in its own sheet, as HQ's does.
                            Row {
                                id: tableBar
                                objectName: "tableButtons-" + row.index
                                visible: row.tables.length > 0
                                anchors.left: parent.left
                                anchors.right: parent.right
                                anchors.bottom: parent.bottom
                                anchors.leftMargin: 12
                                anchors.rightMargin: 12
                                anchors.bottomMargin: 4
                                height: 26
                                spacing: 4
                                Repeater {
                                    model: row.tables
                                    delegate: Button {
                                        id: tableExpand
                                        required property var modelData
                                        required property int index
                                        objectName: "tableExpand-" + row.index + "-" + index
                                        flat: true
                                        font.capitalization: Font.MixedCase
                                        text: "⤢  " + qsTr("Expand")
                                        Accessible.name: qsTr("Expand table")
                                        ToolTip.visible: hovered
                                        ToolTip.text: modelData.title || qsTr("Table")
                                        onClicked: win.openTable(modelData)
                                    }
                                }
                            }
                        }
                    }

                    // Nothing saved to show and the gateway can't be reached: say why, and what happens next.
                    ColumnLayout {
                        id: offline
                        objectName: "offline"
                        readonly property bool shown: chat.count === 0 && backend.offlineReason.length > 0
                                                      && ["unreachable", "signing-in", "connecting"].indexOf(backend.status) >= 0
                        property double now: Date.now()
                        anchors.centerIn: parent
                        width: Math.min(parent.width * 0.8, 460)
                        visible: shown
                        spacing: 14

                        Timer {
                            interval: 1000
                            repeat: true
                            running: offline.shown && backend.retryAt > 0
                            triggeredOnStart: true
                            onTriggered: offline.now = Date.now()
                        }

                        Label {
                            objectName: "offlineTitle"
                            Layout.fillWidth: true
                            horizontalAlignment: Text.AlignHCenter
                            wrapMode: Text.Wrap
                            font.pixelSize: 20
                            font.bold: true
                            text: win.offlineTitle(backend.offlineReason)
                        }
                        Label {
                            objectName: "offlineRecovery"
                            Layout.fillWidth: true
                            horizontalAlignment: Text.AlignHCenter
                            wrapMode: Text.Wrap
                            color: theme.colors.muted
                            text: win.offlineRecovery(backend.offlineReason)
                        }
                        Rectangle {
                            Layout.fillWidth: true
                            implicitHeight: cardText.implicitHeight + 26
                            radius: theme.radius
                            color: theme.colors.selection
                            ColumnLayout {
                                id: cardText
                                anchors.left: parent.left
                                anchors.right: parent.right
                                anchors.verticalCenter: parent.verticalCenter
                                anchors.margins: 14
                                spacing: 2
                                Label {
                                    Layout.fillWidth: true
                                    wrapMode: Text.Wrap
                                    font.bold: true
                                    text: backend.gatewayName
                                }
                                Label {
                                    objectName: "offlineAddress"
                                    Layout.fillWidth: true
                                    wrapMode: Text.Wrap
                                    color: theme.colors.muted
                                    text: backend.gatewayAddress
                                }
                            }
                        }
                        Button {
                            id: offlineTryAgain
                            objectName: "offlineTryAgain"
                            Layout.alignment: Qt.AlignHCenter
                            text: qsTr("Try again")
                            font.capitalization: Font.MixedCase
                            enabled: backend.retryAt > 0
                            onClicked: backend.retryNow()
                            background: Rectangle {
                                implicitWidth: 120
                                implicitHeight: 36
                                radius: theme.radius
                                color: offlineTryAgain.down ? Qt.darker(theme.accent, 1.2)
                                     : offlineTryAgain.hovered ? Qt.lighter(theme.accent, 1.1) : theme.accent
                                opacity: offlineTryAgain.enabled ? 1 : 0.4
                            }
                            contentItem: Label {
                                text: offlineTryAgain.text
                                font: offlineTryAgain.font
                                color: theme.accentForeground
                                horizontalAlignment: Text.AlignHCenter
                                verticalAlignment: Text.AlignVCenter
                            }
                        }
                        Repeater {
                            model: backend.gateways.slice(1)
                            delegate: Button {
                                required property string modelData
                                objectName: "switchTo-" + modelData
                                Layout.alignment: Qt.AlignHCenter
                                flat: true
                                font.capitalization: Font.MixedCase
                                text: qsTr("Switch to %1").arg(modelData)
                                onClicked: backend.use(modelData)
                            }
                        }
                        Label {
                            objectName: "offlineCountdown"
                            Layout.fillWidth: true
                            horizontalAlignment: Text.AlignHCenter
                            color: theme.colors.muted
                            // The seconds count from the real retry time, never a counter of its own.
                            text: backend.retryAt > 0
                                  ? qsTr("Trying again in %1 s").arg(Math.max(1, Math.ceil((backend.retryAt - offline.now) / 1000)))
                                  : qsTr("Connecting…")
                        }
                    }

                    Label {
                        objectName: "empty"
                        anchors.centerIn: parent
                        width: parent.width * 0.7
                        visible: chat.count === 0 && !offline.shown
                        horizontalAlignment: Text.AlignHCenter
                        wrapMode: Text.Wrap
                        color: theme.colors.muted
                        text: win.connected ? qsTr("Say something to %1.").arg(backend.botName)
                                            : win.statusText()
                    }
                }

                // The questions and the prompts for a password, a key, a login or a code sit where you type.
                // The window's own questions take the composer's place, which keeps its draft meanwhile.
            }

            BrowserWatchView {
                id: browserWatchView
                Layout.fillWidth: true
                Layout.fillHeight: true
                visible: backend.browserWatch.open && !win.pageOpen && !win.roomOpen
            }
            ScreenView {
                Layout.fillWidth: true
                Layout.fillHeight: true
                visible: backend.screen.open && !win.pageOpen && !win.roomOpen
            }
            RoomView {
                id: roomView
                Layout.fillWidth: true
                Layout.fillHeight: true
                visible: win.roomOpen && !win.pageOpen
            }
            JobsView {
                Layout.fillWidth: true
                Layout.fillHeight: true
                visible: win.jobsOpen
            }
            BriefsView {
                Layout.fillWidth: true
                Layout.fillHeight: true
                visible: win.briefsOpen
            }
            GBrainView {
                Layout.fillWidth: true
                Layout.fillHeight: true
                visible: win.gbrainOpen
                onAddFact: gbrainSave.ask(backend.gbrain.profile, "")
            }
            KanbanView {
                Layout.fillWidth: true
                Layout.fillHeight: true
                visible: win.kanbanOpen
            }
            TasksView {
                Layout.fillWidth: true
                Layout.fillHeight: true
                visible: win.tasksOpen
            }
            TilesView {
                Layout.fillWidth: true
                Layout.fillHeight: true
                visible: win.tilesOpen
            }
            ArtifactsView {
                Layout.fillWidth: true
                Layout.fillHeight: true
                visible: win.artifactsOpen
            }
            CapabilitiesView {
                Layout.fillWidth: true
                Layout.fillHeight: true
                visible: win.capabilitiesOpen
            }
            SettingsView {
                Layout.fillWidth: true
                Layout.fillHeight: true
                visible: win.settingsOpen
            }

            Repeater {
                objectName: "prompts"
                model: backend.prompts
                delegate: PromptCard {}
            }

            // The composer and what sits over it, for the bot's chat.
            ColumnLayout {
                id: composerColumn
                Layout.fillWidth: true
                Layout.fillHeight: false
                visible: !win.roomOpen && !win.pageOpen && !win.watchOpen
                spacing: 12

                QueueCard {
                    Layout.fillWidth: true
                    visible: backend.queue.count > 0 && !backend.asking
                    onEditRequested: (queueId) => win.editQueued(queueId)
                }

                // Words that couldn't go where they were sent, for a moment.
                Label {
                    id: noticeLabel
                    objectName: "notice"
                    Layout.fillWidth: true
                    visible: noticeTimer.running
                    wrapMode: Text.Wrap
                    color: theme.colors.muted
                    Timer { id: noticeTimer; interval: 5000 }
                    Connections {
                        target: backend
                        function onNotice(text) {
                            noticeLabel.text = text
                            noticeTimer.restart()
                        }
                    }
                }

                // While a reply is read aloud: what it's doing, and Stop (spec 3x-talk, §7.5).
                RowLayout {
                    objectName: "readStrip"
                    Layout.fillWidth: true
                    visible: backend.reader.state !== "idle"
                    Label {
                        objectName: "readStripText"
                        Layout.fillWidth: true
                        text: backend.reader.state === "preparing" ? qsTr("Preparing audio…") : qsTr("Reading aloud")
                        color: theme.colors.muted
                    }
                    Button {
                        objectName: "readStripStop"
                        flat: true
                        focusPolicy: Qt.NoFocus
                        font.capitalization: Font.MixedCase
                        text: qsTr("Stop")
                        onClicked: backend.stopReading()
                    }
                }

                // Reply in thread: the next send starts a thread under this message.
                RowLayout {
                    objectName: "threadBanner"
                    Layout.fillWidth: true
                    visible: backend.threadAnchor.length > 0 && !backend.asking
                    Label {
                        objectName: "threadBannerText"
                        Layout.fillWidth: true
                        text: qsTr("Reply in thread") + " · " + backend.threadAnchor
                        color: theme.colors.muted
                        elide: Text.ElideRight
                    }
                    Button {
                        objectName: "threadBannerClose"
                        flat: true
                        focusPolicy: Qt.NoFocus
                        text: "✕"
                        Accessible.name: qsTr("Cancel")
                        onClicked: backend.cancelThread()
                    }
                }

                RowLayout {
                    objectName: "queueEditStrip"
                    Layout.fillWidth: true
                    visible: win.editing && !backend.asking
                    Label {
                        objectName: "editStripText"
                        Layout.fillWidth: true
                        text: win.queueEditing ? qsTr("Editing queued message")
                            : backend.hasLaterMessages(win.editingKey) ? qsTr("Editing message · later messages will be removed")
                            : qsTr("Editing message")
                        color: theme.colors.muted
                        elide: Text.ElideRight
                    }
                    Button {
                        flat: true
                        focusPolicy: Qt.NoFocus
                        font.capitalization: Font.MixedCase
                        text: qsTr("Cancel")
                        onClicked: win.queueEditing ? win.cancelQueueEdit() : win.endMessageEdit()
                    }
                }

                AttachmentTray {
                    Layout.fillWidth: true
                    visible: backend.tray.count > 0 && !backend.asking
                }

                // Local dev-server addresses from the bot's replies, above the composer: press one to open it
                // in a Chrome app window beside Lookout (HQ's docs/browser-workspace.md).
                Flow {
                    id: browserPreviews
                    objectName: "browserPreviews"
                    Layout.fillWidth: true
                    spacing: 8
                    visible: !backend.asking && backend.browser.previews.length > 0
                    Accessible.role: Accessible.List
                    Accessible.name: qsTr("Browser previews")

                    Repeater {
                        model: backend.browser.previews
                        delegate: Rectangle {
                            id: previewChip
                            required property var modelData
                            required property int index
                            objectName: "browserPreviewChip-" + index
                            height: 30
                            width: previewRow.implicitWidth
                            radius: theme.radius
                            color: theme.colors.selection

                            RowLayout {
                                id: previewRow
                                anchors.fill: parent
                                spacing: 2

                                Button {
                                    id: previewOpen
                                    objectName: "browserPreview-" + previewChip.index
                                    flat: true
                                    focusPolicy: Qt.NoFocus
                                    text: previewChip.modelData.label
                                    font.capitalization: Font.MixedCase
                                    implicitWidth: Math.min(contentItem.implicitWidth + leftPadding + rightPadding, 300)
                                    contentItem: Label {
                                        text: previewOpen.text
                                        color: theme.foreground
                                        font: previewOpen.font
                                        elide: Text.ElideMiddle
                                        verticalAlignment: Text.AlignVCenter
                                    }
                                    Accessible.name: qsTr("Open %1").arg(previewChip.modelData.url)
                                    ToolTip.visible: hovered
                                    ToolTip.text: previewChip.modelData.url
                                    onClicked: backend.browser.openPreview(previewChip.modelData.url)
                                }
                                RoundButton {
                                    objectName: "browserPreviewDismiss-" + previewChip.index
                                    width: 24
                                    height: 24
                                    padding: 0
                                    flat: true
                                    focusPolicy: Qt.NoFocus
                                    text: "×"
                                    Accessible.name: qsTr("Dismiss %1").arg(previewChip.modelData.url)
                                    onClicked: backend.browser.dismissPreview(previewChip.modelData.url)
                                }
                            }
                        }
                    }
                }

                // The slash menu (HQ's spec 3x-composer §9): commands and skills as "/" is typed, then a command's
                // options. Arrow keys move, Tab or Enter picks, Esc closes; a click picks too. Focus stays in the field.
                Rectangle {
                    id: slashPanel
                    objectName: "slashMenu"
                    Layout.fillWidth: true
                    Layout.preferredHeight: Math.min(slashList.contentHeight + 12, 260)
                    visible: backend.slash.open && !win.editing && !backend.asking
                    radius: theme.radius
                    color: theme.background
                    border.color: theme.colors.selection
                    Accessible.role: Accessible.List
                    Accessible.name: qsTr("Commands")
                    ListView {
                        id: slashList
                        objectName: "slashList"
                        anchors.fill: parent
                        anchors.margins: 6
                        clip: true
                        model: backend.slash.rows
                        boundsBehavior: Flickable.StopAtBounds
                        delegate: Loader {
                            required property var modelData
                            required property int index
                            width: slashList.width
                            sourceComponent: modelData.kind === "header" ? slashHeader
                                           : modelData.kind === "command" || modelData.kind === "option" ? slashItem : slashNote
                            property var row: modelData
                        }
                    }
                    Component {
                        id: slashHeader
                        Label {
                            text: row.title
                            color: theme.colors.muted
                            font.pixelSize: 12
                            font.bold: true
                            topPadding: 6
                            leftPadding: 8
                        }
                    }
                    Component {
                        id: slashNote
                        Label {
                            text: row.title
                            color: theme.colors.muted
                            padding: 8
                        }
                    }
                    Component {
                        id: slashItem
                        ItemDelegate {
                            objectName: "slashItem-" + row.index
                            focusPolicy: Qt.NoFocus
                            highlighted: win.slashIndex === row.index
                            onClicked: win.pickSlash(row.index)
                            Accessible.name: row.title + ", " + row.detail
                            contentItem: RowLayout {
                                spacing: 12
                                Label { text: row.title; font.bold: true }
                                Label {
                                    Layout.fillWidth: true
                                    text: row.detail
                                    color: theme.colors.muted
                                    elide: Text.ElideRight
                                }
                            }
                        }
                    }
                }

                // A voice memo's notice: what went wrong, in words, until you close it.
                Rectangle {
                    objectName: "memoNotice"
                    Layout.fillWidth: true
                    visible: backend.memo.notice.title !== undefined
                    implicitHeight: noticeColumn.implicitHeight + 24
                    radius: theme.radius
                    color: theme.colors.selection
                    border.color: backend.memo.notice.tone === "error" ? theme.colors.red
                                  : backend.memo.notice.tone === "warning" ? theme.colors.orange : "transparent"
                    RowLayout {
                        anchors.fill: parent
                        anchors.margins: 12
                        ColumnLayout {
                            id: noticeColumn
                            Layout.fillWidth: true
                            spacing: 2
                            Label {
                                objectName: "memoNoticeTitle"
                                Layout.fillWidth: true
                                text: backend.memo.notice.title || ""
                                font.bold: true
                                wrapMode: Text.Wrap
                            }
                            Label {
                                Layout.fillWidth: true
                                text: backend.memo.notice.message || ""
                                color: theme.colors.muted
                                wrapMode: Text.Wrap
                                maximumLineCount: 4
                            }
                            Label {
                                Layout.fillWidth: true
                                visible: text.length > 0
                                text: backend.memo.notice.detail || ""
                                font.family: "monospace"
                                font.pixelSize: 11
                                color: theme.colors.muted
                                wrapMode: Text.Wrap
                            }
                        }
                        Button {
                            objectName: "memoNoticeAction"
                            visible: backend.memo.notice.action === "dictate"
                            flat: true
                            focusPolicy: Qt.NoFocus
                            font.capitalization: Font.MixedCase
                            text: qsTr("Try Again")
                            onClicked: backend.noticeAction(backend.memo.notice.action)
                        }
                        Button {
                            visible: (backend.memo.notice.detail || "").length > 0 || backend.memo.notice.tone === "error"
                            flat: true
                            focusPolicy: Qt.NoFocus
                            font.capitalization: Font.MixedCase
                            text: qsTr("Copy Details")
                            onClicked: backend.memo.copyNotice()
                        }
                        Button {
                            objectName: "memoNoticeClose"
                            flat: true
                            focusPolicy: Qt.NoFocus
                            text: "✕"
                            Accessible.name: qsTr("Close")
                            onClicked: backend.memo.closeNotice()
                        }
                    }
                }
                // A tip for the mic, until it's closed.
                RowLayout {
                    objectName: "memoTip"
                    Layout.fillWidth: true
                    visible: backend.memo.tip.title !== undefined && backend.memo.phase === "idle"
                    Label {
                        Layout.fillWidth: true
                        text: "🎙  " + (backend.memo.tip.title || "") + "  ·  " + (backend.memo.tip.message || "")
                        wrapMode: Text.Wrap
                    }
                    Button {
                        flat: true
                        focusPolicy: Qt.NoFocus
                        text: "✕"
                        Accessible.name: qsTr("Close tip")
                        onClicked: backend.memo.closeTip()
                    }
                }
                // A memo waiting to be sent from this chat: play it, or take it out.
                Rectangle {
                    objectName: "memoDraft"
                    visible: backend.memo.hasDraft && backend.memo.phase === "idle" && !win.editing
                    implicitWidth: draftRow.implicitWidth + 16
                    implicitHeight: 44
                    radius: 22
                    color: theme.colors.selection
                    RowLayout {
                        id: draftRow
                        anchors.fill: parent
                        anchors.leftMargin: 8
                        anchors.rightMargin: 8
                        Button {
                            objectName: "memoDraftPlay"
                            flat: true
                            focusPolicy: Qt.NoFocus
                            readonly property bool on: backend.memoPlayer.playing && backend.memoPlayer.current === backend.memo.draftPath
                            text: on ? "❚❚" : "▶"
                            Accessible.name: on ? qsTr("Pause Voice Memo") : qsTr("Play Voice Memo")
                            onClicked: backend.memoPlayer.toggle(backend.memo.draftPath)
                        }
                        Label {
                            objectName: "memoDraftLabel"
                            text: backend.memo.draftLabel
                        }
                        Button {
                            objectName: "memoDraftRemove"
                            flat: true
                            focusPolicy: Qt.NoFocus
                            text: "✕"
                            Accessible.name: qsTr("Remove voice memo")
                            onClicked: backend.memo.removeDraft()
                        }
                    }
                }

                // Live Words: what you're saying, as the gateway writes it, above the recorder (spec 3x-live-words, §4).
                // The newest words are lighter: they can still change.
                Label {
                    objectName: "liveWords"
                    Layout.fillWidth: true
                    visible: backend.liveWords.listening && (backend.liveWords.settled.length + backend.liveWords.pending.length) > 0
                             && (backend.dictation.active || ["holding", "locked", "ending", "review"].indexOf(backend.memo.phase) >= 0)
                    textFormat: Text.StyledText
                    wrapMode: Text.Wrap
                    maximumLineCount: 3
                    elide: Text.ElideLeft
                    readonly property string plain: (backend.liveWords.settled + " " + backend.liveWords.pending).trim()
                    function markup(t) { return t.replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/>/g, "&gt;") }
                    text: markup(backend.liveWords.settled) + (backend.liveWords.settled.length > 0 ? " " : "")
                          + "<font color=\"" + theme.colors.muted + "\">" + markup(backend.liveWords.pending) + "</font>"
                    Accessible.name: plain
                }
                // "Voice chat ended · m:ss", for a moment after a conversation you ended.
                Label {
                    objectName: "talkEnded"
                    Layout.alignment: Qt.AlignHCenter
                    visible: backend.talk.endedCaption.length > 0
                    text: backend.talk.endedCaption
                    color: theme.colors.muted
                    font.pixelSize: 12
                }
                // A conversation that ended by itself leaves its card in the composer's place (spec 3x-talk, §6.3).
                Rectangle {
                    objectName: "talkNotice"
                    Layout.fillWidth: true
                    visible: !backend.talk.active && backend.talk.notice.title !== undefined && !backend.asking
                    implicitHeight: talkNoticeColumn.implicitHeight + 24
                    radius: theme.radius
                    color: theme.colors.selection
                    border.color: backend.talk.notice.kind === "paused" ? theme.colors.orange : theme.colors.red
                    ColumnLayout {
                        id: talkNoticeColumn
                        anchors.fill: parent
                        anchors.margins: 12
                        spacing: 4
                        RowLayout {
                            Layout.fillWidth: true
                            Label {
                                text: backend.talk.notice.kind === "paused" ? "⏸" : "⚠"
                                color: backend.talk.notice.kind === "paused" ? theme.colors.orange : theme.colors.red
                            }
                            Label {
                                objectName: "talkNoticeTitle"
                                Layout.fillWidth: true
                                text: backend.talk.notice.title || ""
                                font.bold: true
                                wrapMode: Text.Wrap
                            }
                            Button {
                                flat: true
                                focusPolicy: Qt.NoFocus
                                font.capitalization: Font.MixedCase
                                text: qsTr("Copy Details")
                                onClicked: backend.talk.copyNotice()
                            }
                        }
                        Label {
                            objectName: "talkNoticeMessage"
                            Layout.fillWidth: true
                            text: backend.talk.notice.message || ""
                            wrapMode: Text.Wrap
                        }
                        TextEdit {
                            Layout.fillWidth: true
                            visible: text.length > 0
                            text: backend.talk.notice.detail || ""
                            readOnly: true
                            selectByMouse: true
                            wrapMode: Text.Wrap
                            font.family: "monospace"
                            font.pixelSize: 11
                            color: theme.colors.muted
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            Button {
                                objectName: "talkNoticePrimary"
                                Layout.fillWidth: true
                                visible: backend.talk.notice.action !== "settings"
                                font.capitalization: Font.MixedCase
                                text: backend.talk.notice.action === "resume" ? qsTr("Resume") : qsTr("Try Again")
                                onClicked: { backend.talk.closeNotice(); backend.startTalk() }
                            }
                            Button {
                                objectName: "talkNoticeDone"
                                Layout.fillWidth: true
                                font.capitalization: Font.MixedCase
                                text: qsTr("Done")
                                onClicked: backend.talk.closeNotice()
                            }
                        }
                    }
                }
                // One turn's failure, above the bar, until the next change.
                RowLayout {
                    objectName: "talkProblem"
                    Layout.fillWidth: true
                    visible: backend.talk.active && backend.talk.problem.length > 0 && !backend.asking
                    Label {
                        Layout.fillWidth: true
                        text: "⚠  " + backend.talk.problem
                        wrapMode: Text.Wrap
                        maximumLineCount: 2
                        elide: Text.ElideRight
                    }
                    Button {
                        flat: true
                        focusPolicy: Qt.NoFocus
                        font.capitalization: Font.MixedCase
                        text: qsTr("Copy Details")
                        onClicked: backend.talk.copyProblem()
                    }
                }
                // The conversation bar in the composer's place: level and status, the bot and the time, then Speak
                // Replies, Mute, Stop and End (spec 3x-talk, §6.1). What was typed waits underneath.
                Rectangle {
                    objectName: "talkBar"
                    Layout.fillWidth: true
                    visible: backend.talk.active && !backend.asking
                    implicitHeight: 52
                    radius: theme.radius
                    color: "transparent"
                    border.color: theme.colors.selection
                    Accessible.name: qsTr("Voice conversation with %1").arg(backend.talk.name)
                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: 12
                        anchors.rightMargin: 6
                        spacing: 8
                        Item {
                            Layout.preferredWidth: 30
                            Layout.preferredHeight: 26
                            Row {
                                anchors.centerIn: parent
                                spacing: 3
                                visible: backend.talk.visual === "listen" || backend.talk.visual === "speak"
                                Repeater {
                                    model: backend.talk.bars
                                    delegate: Rectangle {
                                        required property var modelData
                                        width: 3
                                        radius: 1.5
                                        height: 26 * modelData
                                        anchors.verticalCenter: parent.verticalCenter
                                        color: theme.accent
                                        Behavior on height { NumberAnimation { duration: 90 } }
                                    }
                                }
                            }
                            BusyIndicator {
                                anchors.centerIn: parent
                                width: 22
                                height: 22
                                visible: backend.talk.visual === "think" || backend.talk.visual === "wait"
                                running: visible
                            }
                            Label {
                                anchors.centerIn: parent
                                visible: backend.talk.visual === "muted"
                                text: "🔇"
                                color: theme.colors.muted
                            }
                        }
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 0
                            Label {
                                objectName: "talkTitle"
                                Layout.fillWidth: true
                                text: backend.talk.title
                                elide: Text.ElideRight
                                ToolTip.visible: talkTitleHover.hovered
                                ToolTip.text: backend.talk.hint
                                HoverHandler { id: talkTitleHover }
                            }
                            Label {
                                objectName: "talkElapsed"
                                Layout.fillWidth: true
                                text: backend.talk.name + " · " + backend.talk.elapsed
                                color: theme.colors.muted
                                font.pixelSize: 12
                                elide: Text.ElideLeft
                            }
                        }
                        Button {
                            objectName: "talkSpeak"
                            flat: true
                            focusPolicy: Qt.NoFocus
                            checkable: true
                            checked: backend.talk.speaksReplies
                            text: backend.talk.speaksReplies ? "🔊" : "🔈"
                            Accessible.name: qsTr("Speak Replies")
                            ToolTip.visible: hovered
                            ToolTip.text: backend.talk.speaksReplies ? qsTr("Replies are spoken. Click to keep them as text.")
                                                                     : qsTr("Replies stay as text. Click to have them spoken.")
                            onClicked: backend.talk.setSpeaksReplies(!backend.talk.speaksReplies)
                        }
                        Button {
                            objectName: "talkMute"
                            flat: true
                            focusPolicy: Qt.NoFocus
                            highlighted: backend.talk.muted
                            text: backend.talk.muted ? "🔇" : "🎙"
                            Accessible.name: backend.talk.muted ? qsTr("Unmute Microphone") : qsTr("Mute Microphone")
                            onClicked: backend.talk.mute()
                        }
                        Button {
                            objectName: "talkCenter"
                            flat: true
                            focusPolicy: Qt.NoFocus
                            font.capitalization: Font.MixedCase
                            // Its place is kept while it's hidden, so Mute never moves under the pointer.
                            opacity: backend.talk.centerEnabled ? 1 : 0
                            enabled: backend.talk.centerEnabled
                            text: backend.talk.center === "interrupt" ? "✋" : backend.talk.center === "stop" ? "■" : "↑"
                            Accessible.name: backend.talk.center === "sendNow" ? qsTr("Stop Listening and Send") : backend.talk.centerLabel
                            ToolTip.visible: hovered
                            ToolTip.text: backend.talk.centerLabel
                            onClicked: backend.talk.pressCenter()
                        }
                        Button {
                            objectName: "talkEnd"
                            highlighted: true
                            focusPolicy: Qt.NoFocus
                            font.capitalization: Font.MixedCase
                            text: qsTr("End")
                            Accessible.name: qsTr("End Voice Conversation")
                            onClicked: backend.talk.end()
                        }
                    }
                }

                // At the Bottom (spec 1x-activity, §10.1): while the bot works, the line under the chat names each step.
                Label {
                    id: bottomStep
                    objectName: "bottomStep"
                    visible: !win.roomOpen && backend.toolStyle === "bottom" && (backend.liveStep.doing || "").length > 0
                    Layout.fillWidth: true
                    Layout.leftMargin: 8
                    text: backend.liveStep.doing || ""
                    color: theme.colors.muted
                    elide: Text.ElideRight
                    textFormat: Text.PlainText
                    SequentialAnimation on opacity {
                        running: bottomStep.visible
                        loops: Animation.Infinite
                        NumberAnimation { to: 0.5; duration: 700; easing.type: Easing.InOutQuad }
                        NumberAnimation { to: 1; duration: 700; easing.type: Easing.InOutQuad }
                    }
                }
                RowLayout {
                    objectName: "composerRow"
                    Layout.fillWidth: true
                    visible: !backend.asking && !backend.talk.active && backend.talk.notice.title === undefined
                    spacing: 8

                    // Photos and files for the next message (spec 1x-attachments): pick them, or paste a picture.
                    // Dropping them on the window does the same.
                    Button {
                        id: attachButton
                        objectName: "attachButton"
                        flat: true
                        focusPolicy: Qt.NoFocus
                        text: "+"
                        font.pixelSize: 18
                        enabled: backend.ready && !win.editing
                        // On the box's last line, as the box grows.
                        Layout.alignment: Qt.AlignBottom
                        Accessible.name: qsTr("Attach")
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("Attach photos or files")
                        onClicked: attachMenu.popup(attachButton, 0, -attachMenu.implicitHeight)
                        Menu {
                            id: attachMenu
                            objectName: "attachMenu"
                            MenuItem {
                                objectName: "attachFiles"
                                text: qsTr("Photos and files…")
                                onTriggered: filePicker.open()
                            }
                            MenuItem {
                                objectName: "attachMemo"
                                text: qsTr("Voice Memo")
                                // Left out when the mic couldn't record here (spec 3x-talk, §5.4).
                                visible: backend.chatViewOnlyReason.length === 0 && backend.memo.phase === "idle" && !backend.memo.hasDraft
                                height: visible ? implicitHeight : 0
                                onTriggered: backend.memo.open()
                            }
                            MenuItem {
                                objectName: "attachTalk"
                                text: qsTr("Talk with %1").arg(backend.botName)
                                visible: backend.chatViewOnlyReason.length === 0
                                height: visible ? implicitHeight : 0
                                onTriggered: backend.startTalk()
                            }
                            MenuItem {
                                objectName: "attachAskBrain"
                                // HQ 2's Ask GBrain, when the bot has GBrain and this is its own chat.
                                text: qsTr("Ask GBrain…")
                                visible: backend.gbrain.available && !win.roomOpen
                                height: visible ? implicitHeight : 0
                                onTriggered: gbrainAsk.ask(backend.botProfile)
                            }
                            MenuItem {
                                id: pasteItem
                                objectName: "attachPaste"
                                text: qsTr("Paste image")
                                onTriggered: backend.pasteImage()
                            }
                            MenuItem {
                                objectName: "attachLink"
                                text: qsTr("Link…")
                                onTriggered: {
                                    linkField.text = ""
                                    linkDialog.open()
                                }
                            }
                            MenuItem {
                                objectName: "attachFolder"
                                text: qsTr("Folder…") + "  ·  " + qsTr("From your computer")
                                onTriggered: {
                                    backend.openAttachmentFolderPicker()
                                    folderDialog.open()
                                }
                            }
                            onAboutToShow: pasteItem.enabled = backend.canPasteImage()
                        }
                        FileDialog {
                            id: filePicker
                            objectName: "filePicker"
                            title: qsTr("Attach photos or files")
                            fileMode: FileDialog.OpenFiles
                            onAccepted: backend.attach(selectedFiles)
                        }
                    }

                    // While a dictation records, its row takes the field's place (spec 3x-talk, §8).
                    RowLayout {
                        objectName: "dictationBar"
                        Layout.fillWidth: true
                        Layout.preferredHeight: 44
                        visible: backend.dictation.active
                        spacing: 10
                        Button {
                            objectName: "dictationCancel"
                            flat: true
                            focusPolicy: Qt.NoFocus
                            text: "✕"
                            enabled: backend.dictation.phase !== "transcribing"
                            Accessible.name: qsTr("Cancel dictation")
                            onClicked: backend.dictation.cancel()
                        }
                        BusyIndicator {
                            visible: backend.dictation.phase !== "recording"
                            running: visible
                            Layout.preferredWidth: 20
                            Layout.preferredHeight: 20
                        }
                        Label {
                            visible: backend.dictation.phase === "recording"
                            text: "🎙"
                            color: theme.accent
                        }
                        Label {
                            objectName: "dictationTitle"
                            text: backend.dictation.phase === "transcribing" ? qsTr("Transcribing")
                                  : backend.dictation.phase === "starting" ? qsTr("Starting…") : qsTr("Dictating")
                            font.bold: true
                            Accessible.name: text + ", " + backend.dictation.time
                        }
                        Label {
                            objectName: "dictationTime"
                            text: backend.dictation.time
                            color: backend.dictation.nearLimit ? theme.colors.orange : theme.colors.muted
                            font.family: "monospace"
                        }
                        Row {
                            spacing: 3
                            Layout.alignment: Qt.AlignVCenter
                            Repeater {
                                model: backend.dictation.bars
                                delegate: Rectangle {
                                    required property var modelData
                                    width: 3
                                    radius: 1.5
                                    height: 4 + 16 * modelData
                                    anchors.verticalCenter: parent.verticalCenter
                                    color: theme.accent
                                }
                            }
                        }
                        Item { Layout.fillWidth: true }
                        Button {
                            objectName: "dictationDone"
                            flat: true
                            focusPolicy: Qt.NoFocus
                            font.capitalization: Font.MixedCase
                            visible: backend.dictation.phase === "recording"
                            text: qsTr("Done")
                            onClicked: backend.dictation.done()
                        }
                    }
                    // While a voice memo records or waits in review, the recorder takes the field's place.
                    MemoBar {
                        Layout.fillWidth: true
                        visible: ["holding", "locked", "ending", "review"].indexOf(backend.memo.phase) >= 0
                    }
                    // The box wraps and grows with what's typed, up to about eight lines, then it scrolls,
                    // as the room's composer does (spec 3x-composer).
                    ScrollView {
                        visible: ["holding", "locked", "ending", "review"].indexOf(backend.memo.phase) < 0 && !backend.dictation.active
                        Layout.fillWidth: true
                        Layout.maximumHeight: 160
                        ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
                        TextArea {
                            id: composer
                            objectName: "composer"
                            placeholderText: backend.chatViewOnlyReason.length > 0 ? backend.chatViewOnlyReason
                                             : backend.busy ? qsTr("%1 is replying").arg(backend.botName) : qsTr("Message")
                            enabled: backend.ready
                            readOnly: backend.chatViewOnlyReason.length > 0
                            focus: true
                            wrapMode: TextArea.Wrap
                            onTextChanged: {
                                win.slashIndex = -1
                                if (win.editing)
                                    backend.slash.close()
                                else
                                    backend.slash.setText(text)
                            }
                            Keys.onPressed: (event) => {
                                // The slash menu's keys, while it shows.
                                if (slashPanel.visible) {
                                    const count = backend.slash.pickable
                                    if (event.key === Qt.Key_Down && count > 0) {
                                        win.slashIndex = (win.slashIndex + 1) % count
                                        win.showSlashRow()
                                        event.accepted = true
                                        return
                                    }
                                    if (event.key === Qt.Key_Up && count > 0) {
                                        win.slashIndex = win.slashIndex <= 0 ? count - 1 : win.slashIndex - 1
                                        win.showSlashRow()
                                        event.accepted = true
                                        return
                                    }
                                    if (event.key === Qt.Key_Tab && count > 0) {
                                        win.pickSlash(Math.max(0, win.slashIndex))
                                        event.accepted = true
                                        return
                                    }
                                    if ((event.key === Qt.Key_Return || event.key === Qt.Key_Enter) && win.slashIndex >= 0
                                            && !(event.modifiers & Qt.ControlModifier)) {
                                        win.pickSlash(win.slashIndex)
                                        event.accepted = true
                                        return
                                    }
                                    if (event.key === Qt.Key_Escape) {
                                        backend.slash.close()
                                        event.accepted = true
                                        return
                                    }
                                }
                                // A picture on the clipboard, and no words with it, goes into the tray.
                                if (event.matches(StandardKey.Paste) && !win.editing && backend.canPasteImage(true)) {
                                    event.accepted = true
                                    backend.pasteImage()
                                    return
                                }
                                if (event.key !== Qt.Key_Return && event.key !== Qt.Key_Enter)
                                    return
                                // Shift+Enter is a line break: the box takes it and starts a new line.
                                if (event.modifiers & Qt.ShiftModifier)
                                    return
                                event.accepted = true
                                // Ctrl+Enter sends the other way: Queue, or Steer when Queue is what Enter does.
                                if (event.modifiers & Qt.ControlModifier) {
                                    if (!win.editing && composer.text.trim().length > 0)
                                        win.sendComposer(backend.alternateMode())
                                } else {
                                    win.sendComposer()
                                }
                            }
                        }
                    }
                    // The mic (spec 1x-voice §3.1): hold, talk, let go to send. A short press records hands-free;
                    // slide left to cancel, up to lock. Space or Enter on it records hands-free.
                    Button {
                        id: micButton
                        objectName: "memoMic"
                        flat: true
                        text: "🎙"
                        font.pixelSize: 16
                        Layout.alignment: Qt.AlignBottom
                        visible: (backend.memo.phase === "idle" || backend.memo.phase === "pressing" || backend.memo.phase === "holding")
                                 && composer.text.length === 0 && backend.tray.count === 0 && !win.editing && !backend.memo.hasDraft
                                 && !backend.dictation.active
                        enabled: backend.ready && backend.chatViewOnlyReason.length === 0
                        highlighted: backend.memo.phase === "holding"
                        Accessible.name: qsTr("Record Voice Memo")
                        Accessible.description: qsTr("Hold to record, let go to send. Or click to record hands-free.")
                        Keys.onSpacePressed: backend.memo.open()
                        Keys.onReturnPressed: backend.memo.open()
                        Accessible.onPressAction: backend.memo.open()
                        MouseArea {
                            anchors.fill: parent
                            preventStealing: true
                            acceptedButtons: Qt.LeftButton | Qt.RightButton
                            property point start
                            property bool recording: false
                            onPressed: (mouse) => {
                                // A right-click is the voice options (spec 3x-talk, §5.2), never a take.
                                recording = mouse.button === Qt.LeftButton
                                if (!recording)
                                    return
                                start = mapToItem(null, mouse.x, mouse.y)
                                backend.memo.down(micButton.parent.width)
                            }
                            onPositionChanged: (mouse) => {
                                if (!recording)
                                    return
                                const now = mapToItem(null, mouse.x, mouse.y)
                                backend.memo.move(now.x - start.x, now.y - start.y)
                            }
                            onReleased: (mouse) => {
                                if (recording)
                                    backend.memo.up()
                                else if (mouse.button === Qt.RightButton)
                                    voiceMenu.popup(micButton, 0, -voiceMenu.implicitHeight)
                                recording = false
                            }
                            onCanceled: { if (recording) backend.memo.pointerCancel(); recording = false }
                        }
                        // Voice with <bot>: the switches that decide what voice does here.
                        Menu {
                            id: voiceMenu
                            objectName: "voiceMenu"
                            title: qsTr("Voice with %1").arg(backend.botName)
                            MenuItem {
                                objectName: "voiceMenuTalk"
                                text: qsTr("Start Voice Conversation")
                                onTriggered: backend.startTalk()
                            }
                            MenuItem {
                                objectName: "voiceMenuMemo"
                                text: qsTr("Record Voice Memo")
                                onTriggered: backend.memo.open()
                            }
                            MenuItem {
                                objectName: "voiceMenuDictate"
                                // Known off from the gateway's settings: say so, rather than fail after a take.
                                text: backend.speechToTextOn ? qsTr("Dictate with Hermes")
                                                             : qsTr("Dictate with Hermes") + "  ·  " + qsTr("Speech to Text is off")
                                enabled: backend.speechToTextOn
                                onTriggered: backend.dictate()
                            }
                            MenuSeparator {}
                            MenuItem {
                                objectName: "voiceMenuReadReplies"
                                text: qsTr("Read Replies Aloud")
                                checkable: true
                                checked: backend.readRepliesAloud
                                onTriggered: backend.readRepliesAloud = !backend.readRepliesAloud
                            }
                            MenuItem {
                                objectName: "voiceMenuSettings"
                                text: qsTr("Voice Settings…")
                                onTriggered: backend.settings.open("voice")
                            }
                            MenuItem {
                                objectName: "voiceMenuSendOnRelease"
                                text: qsTr("Send Memo on Release")
                                checkable: true
                                checked: backend.memo.sendOnRelease
                                onTriggered: backend.memo.sendOnRelease = !backend.memo.sendOnRelease
                            }
                        }
                    }
                    Button {
                        id: sendButton
                        objectName: "sendButton"
                        // One button: Save while a queued message is edited, Stop while a reply runs and nothing is
                        // typed, Send otherwise. Right-click it to choose how this one message goes.
                        readonly property bool memoSends: backend.memo.phase === "locked" || backend.memo.phase === "review"
                        // While a dictation runs it's Stop Dictation: a tick, which stops and types the words.
                        readonly property bool dictating: backend.dictation.active
                        // With nothing typed and nothing running, the circle is Talk (spec 3x-talk, §5.1).
                        readonly property bool talks: !dictating && !memoSends && !typed && !stops && !win.editing && !backend.memo.hasDraft
                                                      && backend.ready && backend.chatViewOnlyReason.length === 0 && backend.memo.phase === "idle"
                        readonly property bool typed: composer.text.trim().length > 0 || (backend.tray.count > 0 && !win.editing)
                                                      || (backend.memo.hasDraft && !win.editing)
                        readonly property bool stops: backend.busy && !typed && !win.editing
                        text: dictating ? "✓" : memoSends ? qsTr("Send") : talks ? qsTr("Talk") : win.queueEditing ? qsTr("Save") : win.editingKey !== 0 ? qsTr("Send edit") : stops ? qsTr("Stop") : qsTr("Send")
                        Accessible.name: dictating ? qsTr("Stop Dictation") : talks ? qsTr("Talk with %1").arg(backend.botName) : text
                        highlighted: true
                        // An edit of a sent message waits for the reply to end, like the rest of its menu.
                        // Photos and files go once every one of them is up.
                        visible: backend.memo.phase !== "holding"
                        enabled: talks || (dictating && backend.dictation.phase !== "transcribing") || (!dictating && memoSends) || (!dictating && backend.ready && backend.chatViewOnlyReason.length === 0
                                 && (stops || (typed && backend.tray.ready)) && !(win.editingKey !== 0 && backend.busy))
                        focusPolicy: Qt.NoFocus
                        Layout.alignment: Qt.AlignBottom
                        onClicked: dictating ? backend.dictation.done() : memoSends ? backend.memo.send() : talks ? backend.startTalk()
                                   : stops ? backend.stop() : win.sendComposer()
                        TapHandler {
                            acceptedButtons: Qt.RightButton
                            enabled: composer.text.trim().length > 0 && backend.tray.count === 0 && !win.editing && backend.ready
                            onTapped: sendMenu.popup(sendButton, 0, -sendMenu.implicitHeight)
                        }
                        Menu {
                            id: sendMenu
                            objectName: "sendMenu"
                            // Queue is a choice only while a reply runs: idle, every message goes at once.
                            Instantiator {
                                model: backend.busy ? ["auto", "steer", "queue"] : ["auto", "steer"]
                                onObjectAdded: (index, item) => sendMenu.insertItem(index, item)
                                onObjectRemoved: (index, item) => sendMenu.removeItem(item)
                                delegate: MenuItem {
                                    id: choice
                                    required property string modelData
                                    objectName: "sendAs-" + modelData
                                    text: win.modeName(modelData)
                                    onTriggered: win.sendComposer(modelData)
                                    contentItem: ColumnLayout {
                                        spacing: 2
                                        RowLayout {
                                            Label { Layout.fillWidth: true; text: choice.text; font.bold: true }
                                            Label {
                                                text: choice.modelData === backend.sendMode ? "Enter"
                                                    : choice.modelData === backend.alternateMode() ? "Ctrl+Enter" : ""
                                                color: theme.colors.muted
                                            }
                                        }
                                        Label {
                                            Layout.preferredWidth: 300
                                            text: win.modeExplanation(choice.modelData)
                                            wrapMode: Text.Wrap
                                            color: theme.colors.muted
                                        }
                                    }
                                }
                            }
                            MenuSeparator {}
                            Menu {
                                objectName: "sendWhileReplying"
                                title: qsTr("Send while replying")
                                MenuItem {
                                    objectName: "sendWhileReplying-auto"
                                    text: win.modeName("auto")
                                    checkable: true
                                    checked: backend.sendMode === "auto"
                                    onTriggered: backend.sendMode = "auto"
                                }
                                MenuItem {
                                    objectName: "sendWhileReplying-steer"
                                    text: win.modeName("steer")
                                    checkable: true
                                    checked: backend.sendMode === "steer"
                                    onTriggered: backend.sendMode = "steer"
                                }
                                MenuItem {
                                    objectName: "sendWhileReplying-queue"
                                    text: win.modeName("queue")
                                    checkable: true
                                    checked: backend.sendMode === "queue"
                                    onTriggered: backend.sendMode = "queue"
                                }
                            }
                        }
                        background: Rectangle {
                            implicitWidth: 80
                            implicitHeight: 36
                            radius: theme.radius
                            color: !sendButton.enabled ? theme.colors.selection
                                 : sendButton.down ? Qt.darker(theme.accent, 1.2)
                                 : sendButton.hovered ? Qt.lighter(theme.accent, 1.1) : theme.accent
                        }
                        contentItem: Label {
                            text: sendButton.text
                            font: sendButton.font
                            color: sendButton.enabled ? theme.accentForeground : theme.colors.muted
                            horizontalAlignment: Text.AlignHCenter
                            verticalAlignment: Text.AlignVCenter
                        }
                    }
                }
            }

        }
    }

    // The same notice, over a page that takes the chat's place (Settings, Capabilities, …): the composer's own
    // label is hidden while a page shows, so a page's refusals and reminders would otherwise go unseen.
    Label {
        id: pageNoticeLabel
        objectName: "pageNotice"
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 24
        width: Math.min(implicitWidth, parent.width - 48)
        visible: win.pageOpen && noticeTimer.running
        wrapMode: Text.Wrap
        horizontalAlignment: Text.AlignHCenter
        color: theme.colors.muted
        text: noticeLabel.text
        z: 10
    }

    // A Markdown table in a reply, opened as a grid with Copy as Text (HQ's spec 3x-transcript §3.4).
    Dialog {
        id: tableSheet
        objectName: "tableSheet"
        property var table: ({})
        property bool copied: false
        function columnCount() {
            const rows = table.rows || []
            return rows.length > 0 ? rows[0].length : 0
        }
        title: qsTr("Table")
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        width: Math.min(parent ? parent.width - 48 : 900, 900)
        height: Math.min(parent ? parent.height - 48 : 700, 700)
        padding: 16
        onClosed: copied = false
        background: Rectangle {
            color: theme.background
            border.color: theme.colors.selection
            radius: theme.radius
        }
        contentItem: ColumnLayout {
            spacing: 10
            Label {
                objectName: "tableSheetTitle"
                Layout.fillWidth: true
                visible: (tableSheet.table.title || "").length > 0
                text: tableSheet.table.title || ""
                font.bold: true
                font.pixelSize: 18
                elide: Text.ElideRight
            }
            Label {
                objectName: "tableSheetSubtitle"
                Layout.fillWidth: true
                color: theme.colors.muted
                font.pixelSize: 12
                text: qsTr("%n rows", "", Math.max(0, (tableSheet.table.rows || []).length - 1)) + " · "
                      + qsTr("%n columns", "", tableSheet.columnCount())
            }
            ScrollView {
                id: tableScroll
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                contentWidth: tableGrid.implicitWidth
                contentHeight: tableGrid.implicitHeight
                ScrollBar.horizontal: ScrollBar {}
                ScrollBar.vertical: ScrollBar {}
                Column {
                    id: tableGrid
                    spacing: 0
                    Repeater {
                        model: tableSheet.table.rows || []
                        delegate: Row {
                            id: tableRow
                            required property var modelData
                            required property int index
                            spacing: 0
                            Repeater {
                                model: tableRow.modelData
                                delegate: Rectangle {
                                    id: tableCell
                                    required property var modelData
                                    required property int index
                                    width: Math.min(320, Math.max(80, String(modelData).length * 7 + 16))
                                    height: Math.max(32, cellLabel.implicitHeight + 14)
                                    color: tableRow.index === 0 ? theme.colors.selection : "transparent"
                                    border.width: 1
                                    border.color: theme.colors.selection
                                    Label {
                                        id: cellLabel
                                        objectName: "tableCell-" + tableRow.index + "-" + tableCell.index
                                        anchors.fill: parent
                                        anchors.leftMargin: 8
                                        anchors.rightMargin: 8
                                        anchors.topMargin: 6
                                        anchors.bottomMargin: 6
                                        text: String(modelData)
                                        wrapMode: Text.Wrap
                                        font.bold: tableRow.index === 0
                                        horizontalAlignment: (tableSheet.table.numeric || [])[tableCell.index]
                                                             ? Text.AlignRight : Text.AlignLeft
                                        verticalAlignment: Text.AlignVCenter
                                    }
                                }
                            }
                        }
                    }
                }
            }
            RowLayout {
                Layout.fillWidth: true
                Button {
                    objectName: "tableCopyText"
                    font.capitalization: Font.MixedCase
                    text: tableSheet.copied ? qsTr("Copied") : qsTr("Copy as Text")
                    onClicked: {
                        backend.copyText(tableSheet.table.plain || "")
                        tableSheet.copied = true
                        copiedTimer.restart()
                    }
                }
                Item { Layout.fillWidth: true }
                Button {
                    objectName: "tableDone"
                    font.capitalization: Font.MixedCase
                    text: qsTr("Done")
                    onClicked: tableSheet.close()
                }
            }
            Timer {
                id: copiedTimer
                interval: 2000
                onTriggered: tableSheet.copied = false
            }
        }
    }

    // Link… on the + menu (HQ's spec 3x-composer §4): a page to fetch and include with the next message.
    Dialog {
        id: linkDialog
        objectName: "linkDialog"
        title: qsTr("Add Link")
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        width: Math.min(parent ? parent.width - 48 : 460, 460)
        padding: 16
        background: Rectangle {
            color: theme.background
            border.color: theme.colors.selection
            radius: theme.radius
        }
        contentItem: ColumnLayout {
            spacing: 12
            Label {
                objectName: "linkDescription"
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: theme.colors.muted
                text: linkField.text.length > 0 && !backend.isLink(backend.normaliseLink(linkField.text))
                      ? qsTr("Include the full URL, e.g. https://…")
                      : qsTr("The page is fetched and included with your next message.")
            }
            TextField {
                id: linkField
                objectName: "linkField"
                Layout.fillWidth: true
                placeholderText: "https://example.com/post"
                selectByMouse: true
                onAccepted: if (linkAttach.enabled) linkAttach.clicked()
            }
            RowLayout {
                Layout.fillWidth: true
                Button {
                    objectName: "linkCancel"
                    font.capitalization: Font.MixedCase
                    text: qsTr("Cancel")
                    onClicked: linkDialog.close()
                }
                Item { Layout.fillWidth: true }
                Button {
                    id: linkAttach
                    objectName: "linkAttach"
                    font.capitalization: Font.MixedCase
                    text: qsTr("Attach")
                    enabled: backend.isLink(backend.normaliseLink(linkField.text))
                    onClicked: {
                        if (backend.attachLink(linkField.text)) {
                            linkDialog.close()
                            composer.forceActiveFocus()
                        }
                    }
                }
            }
        }
        onOpened: {
            linkField.text = ""
            linkField.forceActiveFocus()
        }
    }

    // Folder… on the + menu (HQ's spec 3x-composer §5): folders on the gateway's computer.
    Dialog {
        id: folderDialog
        objectName: "folderDialog"
        title: qsTr("Add Folder")
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        width: Math.min(parent ? parent.width - 48 : 520, 520)
        height: Math.min(parent ? parent.height - 48 : 620, 620)
        padding: 16
        property bool newFolderOpen: false
        readonly property var pickerProblem: backend.attachmentFolders.problem
        readonly property bool hasProblem: !!pickerProblem && pickerProblem.title !== undefined && pickerProblem.title.length > 0
        background: Rectangle {
            color: theme.background
            border.color: theme.colors.selection
            radius: theme.radius
        }
        contentItem: ColumnLayout {
            spacing: 8
            RowLayout {
                Layout.fillWidth: true
                Label {
                    objectName: "folderPickerPath"
                    Layout.fillWidth: true
                    text: backend.attachmentFolders.dirShown
                    color: theme.colors.muted
                    font.family: win.monoFont
                    font.pixelSize: 12
                    elide: Text.ElideMiddle
                }
                Button {
                    objectName: "folderPickerClose"
                    flat: true
                    font.capitalization: Font.MixedCase
                    text: "✕"
                    Accessible.name: qsTr("Cancel")
                    onClicked: folderDialog.close()
                }
            }
            Label {
                objectName: "folderPickerLoading"
                visible: backend.attachmentFolders.loading
                Layout.fillWidth: true
                horizontalAlignment: Text.AlignHCenter
                color: theme.colors.muted
                text: qsTr("Loading…")
            }
            ColumnLayout {
                visible: folderDialog.hasProblem && !backend.attachmentFolders.loading
                Layout.fillWidth: true
                spacing: 6
                Label {
                    objectName: "folderPickerProblemTitle"
                    Layout.fillWidth: true
                    horizontalAlignment: Text.AlignHCenter
                    font.bold: true
                    text: folderDialog.hasProblem ? folderDialog.pickerProblem.title : ""
                    wrapMode: Text.Wrap
                }
                Label {
                    objectName: "folderPickerProblemBody"
                    Layout.fillWidth: true
                    horizontalAlignment: Text.AlignHCenter
                    visible: text.length > 0
                    color: theme.colors.muted
                    wrapMode: Text.Wrap
                    text: folderDialog.hasProblem && folderDialog.pickerProblem.body !== undefined ? folderDialog.pickerProblem.body : ""
                }
                Button {
                    objectName: "folderPickerRetry"
                    Layout.alignment: Qt.AlignHCenter
                    font.capitalization: Font.MixedCase
                    text: qsTr("Try Again")
                    onClicked: backend.attachmentFolders.retry()
                }
            }
            ItemDelegate {
                objectName: "folderPickerUp"
                Layout.fillWidth: true
                visible: backend.attachmentFolders.canGoUp && !backend.attachmentFolders.loading
                text: "⬆  " + qsTr("Enclosing Folder")
                onClicked: backend.attachmentFolders.up()
            }
            ScrollView {
                id: folderScroll
                Layout.fillWidth: true
                Layout.fillHeight: true
                visible: !backend.attachmentFolders.loading && !folderDialog.hasProblem
                clip: true
                contentWidth: availableWidth
                ColumnLayout {
                    width: folderScroll.availableWidth
                    spacing: 0
                    Repeater {
                        model: backend.attachmentFolders.folders
                        delegate: ItemDelegate {
                            required property var modelData
                            required property int index
                            objectName: "folderPickerFolder-" + index
                            Layout.fillWidth: true
                            text: "📁  " + modelData.name + "  ›"
                            onClicked: backend.attachmentFolders.enter(modelData.path)
                        }
                    }
                    Label {
                        objectName: "folderPickerEmpty"
                        visible: backend.attachmentFolders.folders.length === 0
                        Layout.fillWidth: true
                        horizontalAlignment: Text.AlignHCenter
                        topPadding: 20
                        bottomPadding: 4
                        text: qsTr("No Folders Here")
                    }
                    Label {
                        visible: backend.attachmentFolders.folders.length === 0
                        Layout.fillWidth: true
                        horizontalAlignment: Text.AlignHCenter
                        color: theme.colors.muted
                        text: qsTr("You can still choose this folder.")
                    }
                }
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: 8
                Button {
                    objectName: "folderPickerHidden"
                    flat: true
                    font.capitalization: Font.MixedCase
                    enabled: !backend.attachmentFolders.loading && !folderDialog.hasProblem
                    text: backend.attachmentFolders.showHidden ? qsTr("Hide Hidden") : qsTr("Show Hidden")
                    onClicked: backend.attachmentFolders.toggleHidden()
                }
                Button {
                    objectName: "folderPickerNewFolder"
                    flat: true
                    visible: !backend.attachmentFolders.mkdirUnsupported
                    enabled: !backend.attachmentFolders.loading && !folderDialog.hasProblem && backend.attachmentFolders.canSelect
                    font.capitalization: Font.MixedCase
                    text: qsTr("New Folder")
                    onClicked: {
                        folderDialog.newFolderOpen = true
                        folderNewName.text = ""
                        folderNewName.forceActiveFocus()
                    }
                }
                Item { Layout.fillWidth: true }
                Button {
                    objectName: "folderPickerSelect"
                    font.capitalization: Font.MixedCase
                    text: qsTr("Select Folder")
                    enabled: backend.attachmentFolders.canSelect
                    onClicked: {
                        if (backend.attachmentFolders.canSelect) {
                            backend.attachFolder(backend.attachmentFolders.dir)
                            folderDialog.close()
                        }
                    }
                }
            }
            ColumnLayout {
                visible: folderDialog.newFolderOpen
                Layout.fillWidth: true
                spacing: 4
                RowLayout {
                    Layout.fillWidth: true
                    TextField {
                        id: folderNewName
                        objectName: "folderPickerNewName"
                        Layout.fillWidth: true
                        placeholderText: qsTr("Folder name")
                        selectByMouse: true
                        onAccepted: if (folderCreate.enabled) folderCreate.clicked()
                    }
                    Button {
                        id: folderCreate
                        objectName: "folderPickerCreate"
                        font.capitalization: Font.MixedCase
                        text: qsTr("Create")
                        enabled: backend.attachmentFolders.validFolderName(folderNewName.text)
                        onClicked: {
                            if (backend.attachmentFolders.validFolderName(folderNewName.text)) {
                                backend.attachmentFolders.create(folderNewName.text)
                                folderDialog.newFolderOpen = false
                            }
                        }
                    }
                    Button {
                        objectName: "folderPickerCancelNew"
                        flat: true
                        font.capitalization: Font.MixedCase
                        text: qsTr("Cancel")
                        onClicked: folderDialog.newFolderOpen = false
                    }
                }
                Label {
                    objectName: "folderPickerNewHint"
                    visible: folderNewName.text.length > 0 && !backend.attachmentFolders.validFolderName(folderNewName.text)
                    color: theme.colors.red
                    wrapMode: Text.Wrap
                    text: qsTr("Enter a single folder name, without slashes.")
                }
            }
        }
        onOpened: newFolderOpen = false
        onClosed: {
            newFolderOpen = false
            backend.attachmentFolders.stop()
        }
    }
    Dialog {
        id: folderCreateError
        objectName: "folderCreateError"
        title: qsTr("Couldn’t Create Folder")
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        width: Math.min(parent ? parent.width - 48 : 420, 420)
        padding: 16
        background: Rectangle {
            color: theme.background
            border.color: theme.colors.selection
            radius: theme.radius
        }
        contentItem: ColumnLayout {
            spacing: 12
            Label {
                objectName: "folderCreateErrorText"
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: backend.attachmentFolders.createError
            }
            Button {
                objectName: "folderCreateErrorOk"
                Layout.alignment: Qt.AlignRight
                font.capitalization: Font.MixedCase
                text: qsTr("OK")
                onClicked: {
                    backend.attachmentFolders.clearCreateError()
                    folderCreateError.close()
                }
            }
        }
    }
    Connections {
        target: backend.attachmentFolders
        function onCreateErrorChanged() {
            if (backend.attachmentFolders.createError.length > 0)
                folderCreateError.open()
        }
    }

    StepsSheet {
        id: stepsSheet
        onOpenStep: step => stepDetails.show(step)
    }

    // A step's details: its command or input, what it printed, and how it ended (spec 03, §8.8).
    Popup {
        id: stepDetails
        objectName: "stepDetails"
        property var step: ({})
        function show(value) {
            step = value
            open()
        }
        anchors.centerIn: parent
        focus: true
        width: Math.min(parent.width - 48, 720)
        height: Math.min(parent.height - 48, detailsColumn.implicitHeight + 32)
        modal: true
        padding: 16
        background: Rectangle {
            color: theme.background
            border.color: theme.colors.selection
            radius: theme.radius
        }
        ScrollView {
            id: detailsScroll
            anchors.fill: parent
            contentWidth: availableWidth
            ColumnLayout {
                id: detailsColumn
                width: detailsScroll.availableWidth
                spacing: 8
                RowLayout {
                    Layout.fillWidth: true
                    Label {
                        objectName: "stepDetailsTitle"
                        Layout.fillWidth: true
                        text: stepDetails.step.title || ""
                        font.bold: true
                        wrapMode: Text.Wrap
                        textFormat: Text.PlainText
                    }
                    Label {
                        visible: !!stepDetails.step.failed
                        text: qsTr("Failed")
                        color: theme.colors.red
                    }
                }
                Repeater {
                    model: stepDetails.step.sections || []
                    delegate: ColumnLayout {
                        required property var modelData
                        Layout.fillWidth: true
                        spacing: 4
                        Label {
                            text: modelData.label
                            color: theme.colors.muted
                        }
                        Rectangle {
                            Layout.fillWidth: true
                            implicitHeight: sectionText.implicitHeight + 16
                            radius: theme.radius
                            color: theme.colors.selection
                            TextEdit {
                                id: sectionText
                                anchors.fill: parent
                                anchors.margins: 8
                                text: modelData.text
                                textFormat: TextEdit.PlainText
                                wrapMode: TextEdit.WrapAnywhere
                                readOnly: true
                                selectByMouse: true
                                color: theme.foreground
                                selectionColor: theme.accent
                                selectedTextColor: theme.accentForeground
                                font.family: modelData.code ? "monospace" : win.font.family
                            }
                        }
                    }
                }
                Label {
                    visible: (stepDetails.step.sections || []).length === 0
                    text: qsTr("No details were kept for this step.")
                    color: theme.colors.muted
                }
            }
        }
    }

    Popup {
        id: help
        objectName: "help"
        anchors.centerIn: Overlay.overlay
        modal: true
        focus: true
        padding: 24
        background: Rectangle {
            color: theme.background
            border.color: theme.colors.selection
            radius: theme.radius
        }

        ColumnLayout {
            spacing: 8
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true

            Repeater {
                model: [
                    { keys: "Enter", action: qsTr("Send the message") },
                    { keys: "Shift+Enter", action: qsTr("Start a new line in the message") },
                    { keys: "Ctrl+Enter", action: qsTr("Queue the message, or steer it if Queue is chosen") },
                    { keys: "Esc", action: qsTr("Stop the reply") },
                    { keys: "Ctrl+L", action: qsTr("Go to the message box") },
                    { keys: "Ctrl+F", action: qsTr("Find in the chat") },
                    { keys: "Ctrl+B", action: qsTr("Show or hide your chats") },
                    { keys: "Ctrl+Tab", action: qsTr("Next chat tab (Ctrl+Shift+Tab for the one before)") },
                    { keys: "Ctrl+K", action: qsTr("Search chats, pages, bots and actions") },
                    { keys: "Ctrl+N", action: qsTr("Start a new chat") },
                    { keys: "Alt+Left", action: qsTr("Go back to the chat before") },
                    { keys: "Ctrl+I", action: qsTr("Show or hide the details") },
                    { keys: "Alt+Right", action: qsTr("Go forward again") },
                    { keys: "Ctrl+Shift+A", action: qsTr("Approve the oldest command once") },
                    { keys: "Ctrl+Shift+D", action: qsTr("Deny the oldest command") },
                    { keys: "Ctrl+Shift+S", action: qsTr("Dictate with Hermes, and stop to type the words") },
                    { keys: "Ctrl+End", action: qsTr("Go to the newest message") },
                    { keys: "Ctrl+Home", action: qsTr("Go to the oldest message shown") },
                    { keys: "Ctrl+G", action: qsTr("Switch to another gateway") },
                    { keys: "Ctrl+,", action: qsTr("Open Settings") },
                    { keys: "?", action: qsTr("Show or hide the shortcuts") },
                    { keys: "Ctrl+W", action: qsTr("Close the window") }
                ]
                delegate: RowLayout {
                    required property var modelData
                    spacing: 24

                    Label {
                        Layout.preferredWidth: 112
                        text: modelData.keys
                        color: theme.accent
                        font.bold: true
                    }
                    Label { text: modelData.action }
                }
            }
        }
    }
}
