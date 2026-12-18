// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// A bot's questions (clarify), or its prompt for a value: the sudo password, a key, a password
// manager's master password, a login to save, a one-time code. The words follow HQ's spec 1x-questions,
// §4.3 and §4.5. What is typed goes from the field to the gateway and nowhere else.
Rectangle {
    id: card
    required property int number
    required property string method
    required property string gateway
    required property var params
    required property var questions
    required property bool sending

    readonly property bool asking: method === "clarify"
    readonly property bool connected: backend.status === "connected" || gateway !== backend.gatewayName
    // Our own gateway's bot has a name; another gateway's is "the bot".
    readonly property string botName: gateway === backend.gatewayName ? backend.botName : ""
    property bool failed: false

    objectName: "prompt-" + number
    Layout.fillWidth: true
    implicitHeight: column.implicitHeight + 24
    radius: theme.radius
    color: theme.colors.selection
    border.color: theme.accent

    function bot(capital) {
        return botName.length > 0 ? botName : capital ? qsTr("The bot") : qsTr("the bot")
    }
    function text(key) {
        return params && params[key] ? String(params[key]) : ""
    }
    function manager() {
        return text("display_name") || text("backend") || qsTr("Password Manager")
    }

    readonly property string title: {
        switch (method) {
        case "clarify": return questions.length > 1 ? qsTr("Question %1 of %2").arg(page + 1).arg(questions.length)
                                                    : qsTr("Question")
        case "sudo": return qsTr("Administrator Password")
        case "secret": return qsTr("%1 Needs a Key").arg(bot(true))
        case "vault.unlock_prompt": return qsTr("Unlock %1").arg(manager())
        case "vault.save_login": return qsTr("Save Your %1 Login?").arg(text("site") || text("origin") || qsTr("Site"))
        case "vault.code": return qsTr("Verification Code for %1").arg(text("site") || qsTr("This Site"))
        }
        return ""
    }
    readonly property string body: {
        switch (method) {
        case "sudo": return qsTr("Review the command before entering your sudo password. Your password is sent to %1 to run it and kept for this session.").arg(bot(false))
        case "secret": return text("prompt") || qsTr("%1 needs a key to continue.").arg(bot(true))
        case "vault.unlock_prompt": return qsTr("%1 wants to sign in to a site with a login saved in %2. Enter your master password to unlock it for this session. It goes straight to %2 on this computer and is never stored or shown to %3.").arg(bot(true)).arg(manager()).arg(bot(false))
        case "vault.save_login": return qsTr("%1 reached a sign-in page at %2 and has no login for it. Enter it once here. It is encrypted on this computer and filled into the page without %3 ever seeing the password.").arg(bot(true)).arg(text("origin") || text("site")).arg(bot(false))
        case "vault.code": return qsTr("%1 is asking for a one-time code (text message, email or authenticator app). Enter it here and it's typed into the page. %2 never sees it.").arg(text("site") || qsTr("The site")).arg(bot(true))
        }
        return ""
    }

    function sendValue() {
        if (!valueReady || sending)
            return
        const sent = method === "vault.save_login" ? backend.saveLogin(number, field.text, secondField.text)
                                                   : backend.answerPrompt(number, field.text)
        failed = !sent
    }
    function decline() {
        const sent = method === "vault.save_login" ? backend.saveLogin(number, "", "") : backend.answerPrompt(number, "")
        failed = !sent
    }
    readonly property bool valueReady: method === "vault.save_login"
                                       ? field.text.trim().length > 0 && secondField.text.length > 0
                                       : field.text.length > 0

    // The questions: one page each, with what was picked or typed kept per question.
    property int page: 0
    property var picks: []
    property var others: []
    property var otherOpen: []

    function setAt(list, i, value) {
        const copy = list.slice()
        copy[i] = value
        return copy
    }
    function labels(q) {
        return (q.choices || []).map(c => c.label)
    }
    // A reconnect's replay carries the answers already locked; they fill what hasn't been touched.
    function prefill() {
        let picked = picks.slice(), typed = others.slice(), open = otherOpen.slice()
        for (let i = 0; i < questions.length; ++i) {
            if (picked[i] !== undefined)
                continue
            picked[i] = []
            typed[i] = ""
            open[i] = false
            const q = questions[i]
            const answer = q.answer
            if (typeof answer !== "string" || answer.length === 0)
                continue
            const known = labels(q)
            if (known.length === 0) {
                typed[i] = answer
            } else if (q.multi) {
                let items = []
                try { items = JSON.parse(answer) } catch (e) { items = [answer] }
                if (!Array.isArray(items))
                    items = [String(items)]
                picked[i] = items.filter(item => known.indexOf(item) >= 0)
                const rest = items.filter(item => known.indexOf(item) < 0)
                if (rest.length > 0) {
                    typed[i] = rest.join(", ")
                    open[i] = true
                }
            } else if (known.indexOf(answer) >= 0) {
                picked[i] = [answer]
            } else {
                typed[i] = answer
                open[i] = true
            }
        }
        picks = picked
        others = typed
        otherOpen = open
    }
    onQuestionsChanged: prefill()
    Component.onCompleted: prefill()

    function toggle(i, label, multi) {
        const current = picks[i] || []
        if (multi) {
            picks = setAt(picks, i, current.indexOf(label) >= 0 ? current.filter(l => l !== label) : current.concat([label]))
        } else {
            picks = setAt(picks, i, [label])
            otherOpen = setAt(otherOpen, i, false)
        }
    }
    function openOther(i, multi) {
        const open = !otherOpen[i]
        otherOpen = setAt(otherOpen, i, open)
        if (open && !multi)
            picks = setAt(picks, i, [])
    }
    // What a page sends (spec 1x, §4.3): a multi-select's picks and typed text as a JSON array, a
    // single pick or the typed text, or null when nothing was given.
    function staged(i) {
        const q = questions[i]
        const typed = otherOpen[i] || labels(q).length === 0 ? String(others[i] || "").trim() : ""
        const picked = picks[i] || []
        if (q.multi) {
            const all = typed.length > 0 ? picked.concat([typed]) : picked
            return all.length > 0 ? JSON.stringify(all) : null
        }
        if (picked.length > 0)
            return picked[0]
        return typed.length > 0 ? typed : null
    }
    readonly property bool answered: {
        void picks; void others; void otherOpen
        for (let i = 0; i < questions.length; ++i)
            if (staged(i) !== null)
                return true
        return false
    }
    function sendAnswers() {
        if (!answered || sending)
            return
        const answers = []
        for (let i = 0; i < questions.length; ++i)
            answers.push(staged(i))
        failed = !backend.answerQuestions(number, answers)
    }
    function next() {
        if (page < questions.length - 1)
            page += 1
        else
            sendAnswers()
    }

    Connections {
        target: backend
        function onPromptFailed(failedNumber) {
            if (failedNumber === card.number)
                card.failed = true
        }
    }

    ColumnLayout {
        id: column
        anchors.fill: parent
        anchors.margins: 12
        spacing: 8

        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            Label {
                objectName: "promptTitle-" + card.number
                Layout.fillWidth: true
                text: card.title
                font.bold: true
                wrapMode: Text.Wrap
                textFormat: Text.PlainText
            }
            Button {
                objectName: "questionSkip-" + card.number
                visible: card.asking
                flat: true
                text: qsTr("Skip")
                font.capitalization: Font.MixedCase
                enabled: !card.sending && card.connected
                onClicked: card.failed = !backend.skipQuestions(card.number)
            }
        }
        // One of the other saved gateways asked, not the one in the window.
        Label {
            visible: card.gateway.length > 0 && card.gateway !== backend.gatewayName
            text: qsTr("From %1").arg(card.gateway)
            color: theme.colors.muted
        }

        // A prompt for a value.
        Label {
            Layout.fillWidth: true
            visible: !card.asking && card.body.length > 0
            text: card.body
            wrapMode: Text.Wrap
            textFormat: Text.PlainText
        }
        Label {
            objectName: "promptCommand-" + card.number
            Layout.fillWidth: true
            visible: card.method === "sudo" || (card.method === "secret" && card.text("env_var").length > 0)
            text: card.method === "sudo"
                  ? (card.text("command") || qsTr("%1 didn't say which command. Choose Don't Send if you can't check it in the conversation.").arg(card.bot(true)))
                  : card.text("env_var")
            font.family: card.method === "sudo" && !card.text("command") ? font.family : "monospace"
            color: card.method === "sudo" && !card.text("command") ? theme.colors.muted : theme.foreground
            wrapMode: Text.WrapAnywhere
            textFormat: Text.PlainText
        }
        TextField {
            id: field
            objectName: "promptField-" + card.number
            Layout.fillWidth: true
            visible: !card.asking
            enabled: !card.sending
            focus: !card.asking
            echoMode: card.method === "vault.save_login" || card.method === "vault.code" ? TextInput.Normal : TextInput.Password
            inputMethodHints: Qt.ImhSensitiveData | Qt.ImhNoPredictiveText | Qt.ImhNoAutoUppercase
            placeholderText: {
                switch (card.method) {
                case "sudo": return qsTr("sudo password")
                case "secret": return card.text("env_var") || qsTr("secret value")
                case "vault.unlock_prompt": return qsTr("Master password")
                case "vault.save_login": return qsTr("Email or username")
                case "vault.code": return qsTr("Code")
                }
                return ""
            }
            onAccepted: card.method === "vault.save_login" ? secondField.forceActiveFocus() : card.sendValue()
        }
        TextField {
            id: secondField
            objectName: "promptField2-" + card.number
            Layout.fillWidth: true
            visible: card.method === "vault.save_login"
            enabled: !card.sending
            echoMode: TextInput.Password
            inputMethodHints: Qt.ImhSensitiveData | Qt.ImhNoPredictiveText | Qt.ImhNoAutoUppercase
            placeholderText: qsTr("Password")
            onAccepted: card.sendValue()
        }
        RowLayout {
            visible: !card.asking
            spacing: 8
            AccentButton {
                objectName: "promptSend-" + card.number
                text: {
                    switch (card.method) {
                    case "vault.unlock_prompt": return qsTr("Unlock")
                    case "vault.save_login": return qsTr("Save and Sign In")
                    case "vault.code": return qsTr("Enter Code")
                    }
                    return qsTr("Send")
                }
                enabled: card.valueReady && card.connected && !card.sending
                onClicked: card.sendValue()
            }
            Button {
                id: declineButton
                objectName: "promptDecline-" + card.number
                flat: true
                font.capitalization: Font.MixedCase
                enabled: card.connected && !card.sending
                text: {
                    switch (card.method) {
                    case "vault.unlock_prompt": return qsTr("Keep Locked")
                    case "vault.save_login": return qsTr("Don't Save")
                    case "vault.code": return qsTr("Skip")
                    }
                    return qsTr("Don't Send")
                }
                onClicked: card.decline()
                contentItem: Label {
                    text: declineButton.text
                    font: declineButton.font
                    color: theme.colors.red
                    opacity: declineButton.enabled ? 1 : 0.4
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                }
            }
        }

        // The questions, one page each.
        Repeater {
            model: card.asking ? card.questions : []
            delegate: ColumnLayout {
                id: pageColumn
                required property var modelData
                required property int index
                readonly property var choices: modelData.choices || []
                readonly property bool multi: !!modelData.multi
                Layout.fillWidth: true
                visible: index === card.page
                spacing: 4

                Label {
                    Layout.fillWidth: true
                    text: pageColumn.modelData.question
                    font.bold: true
                    wrapMode: Text.WrapAnywhere
                    textFormat: Text.PlainText
                }
                Label {
                    visible: pageColumn.multi
                    text: qsTr("Choose any that apply.")
                    color: theme.colors.muted
                }
                Repeater {
                    model: pageColumn.choices
                    delegate: Loader {
                        id: choiceSlot
                        required property var modelData
                        required property int index
                        Layout.fillWidth: true
                        sourceComponent: pageColumn.multi ? multiChoice : singleChoice
                        readonly property string choiceText: modelData.label + (modelData.recommended ? "   " + qsTr("Recommended") : "")
                        readonly property bool picked: (card.picks[pageColumn.index] || []).indexOf(modelData.label) >= 0
                        readonly property string name: "choice-" + card.number + "-" + pageColumn.index + "-" + index
                        Component {
                            id: multiChoice
                            CheckBox {
                                objectName: choiceSlot.name
                                text: choiceSlot.choiceText
                                checkable: false
                                checked: choiceSlot.picked
                                enabled: !card.sending
                                onClicked: card.toggle(pageColumn.index, choiceSlot.modelData.label, true)
                            }
                        }
                        Component {
                            id: singleChoice
                            RadioButton {
                                objectName: choiceSlot.name
                                text: choiceSlot.choiceText
                                checkable: false
                                checked: choiceSlot.picked
                                enabled: !card.sending
                                onClicked: card.toggle(pageColumn.index, choiceSlot.modelData.label, false)
                            }
                        }
                    }
                }
                Loader {
                    visible: pageColumn.choices.length > 0
                    sourceComponent: pageColumn.multi ? multiOther : singleOther
                    readonly property string name: "questionOther-" + card.number + "-" + pageColumn.index
                    readonly property bool open: !!card.otherOpen[pageColumn.index]
                    Component {
                        id: multiOther
                        CheckBox {
                            objectName: parent ? parent.name : ""
                            text: qsTr("Something else…")
                            checkable: false
                            checked: parent ? parent.open : false
                            enabled: !card.sending
                            onClicked: card.openOther(pageColumn.index, true)
                        }
                    }
                    Component {
                        id: singleOther
                        RadioButton {
                            objectName: parent ? parent.name : ""
                            text: qsTr("Something else…")
                            checkable: false
                            checked: parent ? parent.open : false
                            enabled: !card.sending
                            onClicked: card.openOther(pageColumn.index, false)
                        }
                    }
                }
                TextField {
                    objectName: "questionText-" + card.number + "-" + pageColumn.index
                    Layout.fillWidth: true
                    visible: pageColumn.choices.length === 0 || !!card.otherOpen[pageColumn.index]
                    enabled: !card.sending
                    placeholderText: pageColumn.choices.length === 0 ? qsTr("Type your answer…") : qsTr("Something else")
                    Component.onCompleted: text = card.others[pageColumn.index] || ""
                    onTextEdited: card.others = card.setAt(card.others, pageColumn.index, text)
                    onVisibleChanged: if (visible && pageColumn.visible) forceActiveFocus()
                    onAccepted: card.next()
                }
            }
        }
        RowLayout {
            visible: card.asking
            Layout.fillWidth: true
            spacing: 8
            Button {
                objectName: "questionBack-" + card.number
                visible: card.page > 0
                flat: true
                font.capitalization: Font.MixedCase
                text: qsTr("Back")
                enabled: !card.sending
                onClicked: card.page -= 1
            }
            Item { Layout.fillWidth: true }
            AccentButton {
                objectName: "questionNext-" + card.number
                readonly property bool last: card.page >= card.questions.length - 1
                text: !last ? qsTr("Next") : card.sending ? qsTr("Sending…") : qsTr("Send")
                enabled: !last || (card.answered && card.connected && !card.sending)
                onClicked: card.next()
            }
        }

        Label {
            objectName: "promptError-" + card.number
            visible: card.failed
            text: qsTr("Could not send your answer")
            color: theme.colors.red
        }
    }
}
