// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Settings › Voice (HQ's spec 3x-talk, §9): Voice Conversation, Speech to Text and Text to Speech. The gateway's rows
// are this bot's settings on its gateway, saved a moment after each change; Lookout's own switches are kept here.
Item {
    id: page
    objectName: "voiceView"
    readonly property var voice: backend.voiceSettings

    component Heading: Label {
        Layout.topMargin: 16
        color: theme.colors.muted
        font.pixelSize: 12
        font.bold: true
    }

    // One of the gateway's settings, drawn by its kind.
    component Setting: ColumnLayout {
        id: setting
        required property var modelData
        Layout.fillWidth: true
        spacing: 2
        RowLayout {
            Layout.fillWidth: true
            Layout.topMargin: 6
            Layout.bottomMargin: 6
            spacing: 16
            Label {
                Layout.fillWidth: true
                text: setting.modelData.label
                wrapMode: Text.Wrap
            }
            Switch {
                objectName: visible ? "voice-" + setting.modelData.key : ""
                visible: setting.modelData.kind === "switch"
                checked: setting.modelData.value === true
                onToggled: page.voice.set(setting.modelData.key, checked)
            }
            ComboBox {
                objectName: visible ? "voice-" + setting.modelData.key : ""
                visible: setting.modelData.kind === "choice"
                Layout.preferredWidth: 240
                model: setting.modelData.options
                textRole: "label"
                valueRole: "value"
                currentIndex: {
                    const options = setting.modelData.options || []
                    for (let i = 0; i < options.length; ++i)
                        if (options[i].value === setting.modelData.value)
                            return i
                    return -1
                }
                displayText: currentIndex < 0 ? qsTr("Not set") : currentText
                onActivated: (index) => page.voice.set(setting.modelData.key, setting.modelData.options[index].value)
            }
            TextField {
                objectName: visible ? "voice-" + setting.modelData.key : ""
                visible: setting.modelData.kind === "text"
                Layout.preferredWidth: 240
                text: setting.modelData.value === undefined || setting.modelData.value === null ? "" : String(setting.modelData.value)
                onEditingFinished: if (text !== String(setting.modelData.value || "")) page.voice.set(setting.modelData.key, text.trim())
            }
            SpinBox {
                objectName: visible ? "voice-" + setting.modelData.key : ""
                visible: setting.modelData.kind === "number"
                from: setting.modelData.min || 0
                to: setting.modelData.max || 600
                editable: true
                value: Number(setting.modelData.value || 0)
                onValueModified: page.voice.set(setting.modelData.key, value)
            }
        }
        Label {
            Layout.fillWidth: true
            visible: text.length > 0
            text: setting.modelData.description || ""
            color: theme.colors.muted
            font.pixelSize: 12
            wrapMode: Text.Wrap
        }
    }

    // Lookout's own switch, with a word on what it does.
    component LocalSwitch: ColumnLayout {
        id: local
        property string label
        property string note
        property bool on
        signal toggled(bool on)
        Layout.fillWidth: true
        spacing: 2
        RowLayout {
            Layout.fillWidth: true
            Layout.topMargin: 6
            Layout.bottomMargin: 6
            spacing: 16
            Label {
                Layout.fillWidth: true
                text: local.label
                wrapMode: Text.Wrap
            }
            Switch {
                objectName: local.objectName + "Switch"
                checked: local.on
                onToggled: local.toggled(checked)
            }
        }
        Label {
            Layout.fillWidth: true
            text: local.note
            color: theme.colors.muted
            font.pixelSize: 12
            wrapMode: Text.Wrap
        }
    }

    ScrollView {
        anchors.fill: parent
        contentWidth: availableWidth

        ColumnLayout {
            width: Math.min(parent.width - 48, 680)
            x: 24
            spacing: 4

            Heading { text: qsTr("VOICE CONVERSATION") }
            Label {
                Layout.fillWidth: true
                text: qsTr("To talk with a bot, click Talk, the button next to the message field.")
                wrapMode: Text.Wrap
            }
            // Voice Model (HQ's specs 3x-gpt-live §2, 3x-grok-live §2): this computer's choice of engine for Talk; until it's
            // chosen, the gateway's voice mode shows.
            RowLayout {
                Layout.fillWidth: true
                Layout.topMargin: 6
                spacing: 16
                Label {
                    Layout.fillWidth: true
                    text: qsTr("Voice Model")
                }
                ComboBox {
                    id: engineBox
                    objectName: "voiceEngine"
                    readonly property var engines: ["standard", "gpt-live", "grok-live"]
                    model: [qsTr("Standard"), qsTr("GPT-Live"), qsTr("Grok Live")]
                    currentIndex: Math.max(0, engines.indexOf(backend.shownVoiceEngine))
                    onActivated: (index) => backend.voiceEngine = engines[index]
                    Component.onCompleted: backend.checkLiveVoice(false)
                }
            }
            Label {
                objectName: "voiceEngineNote"
                Layout.fillWidth: true
                color: theme.colors.muted
                font.pixelSize: 12
                wrapMode: Text.Wrap
                readonly property string engine: backend.shownVoiceEngine
                readonly property bool known: backend.liveVoice.checked === true && backend.liveVoice.engine === engine
                text: engine === "standard"
                      ? qsTr("Your gateway turns your speech into text, the bot answers, and its voice reads the reply.")
                      : !known ? (engine === "gpt-live" ? qsTr("Checking whether this gateway can use GPT-Live…")
                                                        : qsTr("Checking whether this bot can use Grok Live…"))
                      : !backend.liveVoice.available
                        ? (engine === "gpt-live"
                           ? qsTr("GPT-Live isn’t available on this gateway, so Talk uses the standard voice. %1").arg(backend.liveVoice.reason || "")
                           : qsTr("Grok Live isn’t available for this bot, so Talk uses the standard voice. %1").arg(backend.liveVoice.reason || ""))
                      : engine === "gpt-live"
                        ? qsTr("OpenAI’s GPT-Live voice holds the conversation, and every request becomes a message to the bot. Your voice goes to OpenAI, straight from this computer, and your gateway’s OpenAI key pays for the time, about $0.05 a minute.")
                        : qsTr("xAI’s Grok voice holds the conversation, and every request becomes a message to the bot. Your voice goes to xAI, straight from this computer.")
            }
            LocalSwitch {
                objectName: "voiceLiveWords"
                label: qsTr("Words as You Speak")
                note: !backend.liveWordsOn ? qsTr("Off: your gateway turns your speech into text after you stop.")
                      : backend.wordsHere ? qsTr("This computer writes your words as you record a memo, dictate or talk.")
                      : backend.liveWordsOffered ? qsTr("Your gateway writes your words as you record a memo or dictate. If it can’t, or in Talk, your speech is transcribed when you stop.")
                      : qsTr("Live Transcription is off on your gateway, or its provider runs on its computer, so your speech is transcribed when you stop. Turn it on in Speech to Text.")
                on: backend.liveWordsOn
                onToggled: (on) => backend.liveWordsOn = on
            }
            // Words From (HQ's hq.voice.liveWordsSource): this computer's speech model, or the gateway.
            RowLayout {
                visible: backend.liveWordsOn
                Layout.fillWidth: true
                spacing: 16
                Label {
                    Layout.fillWidth: true
                    text: qsTr("Words From")
                }
                ComboBox {
                    objectName: "wordsFrom"
                    readonly property var sources: ["computer", "hermes"]
                    model: [qsTr("This Computer"), qsTr("Hermes")]
                    currentIndex: Math.max(0, sources.indexOf(backend.wordsSource))
                    onActivated: (index) => backend.wordsSource = sources[index]
                }
            }
            // The speech model (HQ's More Accurate Words): Parakeet, downloaded only when the person chooses.
            ColumnLayout {
                id: speech
                objectName: "speechModel"
                visible: backend.liveWordsOn && backend.wordsSource === "computer"
                Layout.fillWidth: true
                spacing: 4
                readonly property var model: backend.speechModel
                readonly property string state: model.state
                readonly property string size: qsTr("%1 MB").arg(Math.round(model.downloadSize / 1000000))
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 16
                    Label {
                        Layout.fillWidth: true
                        text: qsTr("Speech Model")
                    }
                    Label {
                        objectName: "speechModelState"
                        color: theme.colors.muted
                        text: speech.state === "downloading" ? qsTr("Downloading… %1%").arg(Math.floor(speech.model.progress * 100))
                              : speech.state === "preparing" ? qsTr("Getting ready…")
                              : speech.state === "ready" ? qsTr("Parakeet, English")
                              : ""
                    }
                    Button {
                        objectName: "speechModelAction"
                        visible: speech.state !== "unavailable" && speech.state !== "preparing"
                        text: speech.state === "downloading" ? qsTr("Cancel")
                              : speech.state === "ready" ? qsTr("Remove")
                              : speech.state === "failed" ? qsTr("Try Again")
                              : qsTr("Download (%1)").arg(speech.size)
                        onClicked: {
                            if (speech.state === "downloading")
                                speech.model.cancelDownload()
                            else if (speech.state === "ready")
                                speech.model.remove()
                            else
                                speech.model.download()
                        }
                    }
                }
                Label {
                    objectName: "speechModelNote"
                    Layout.fillWidth: true
                    color: speech.state === "failed" ? theme.colors.red : theme.colors.muted
                    font.pixelSize: 12
                    wrapMode: Text.Wrap
                    text: speech.state === "unavailable" || speech.state === "failed" ? speech.model.reason
                          : speech.state === "ready" && !backend.wordsHere ? qsTr("Parakeet hears English only, so your gateway hears your words.")
                          : speech.state === "ready" ? qsTr("Parakeet hears your memos, dictation and Talk on this computer.")
                          : qsTr("Parakeet, the English model HQ uses, hears your words on this computer with fewer wrong words than most gateways. It’s a %1 download, kept until you remove it. Until then, your gateway hears your words.").arg(speech.size)
                }
            }
            // Word Fixes (HQ's spec 3x-live-words §5): words written in place of what was heard, kept on this computer.
            ColumnLayout {
                id: fixes
                objectName: "wordFixes"
                Layout.fillWidth: true
                Layout.topMargin: 6
                spacing: 4
                property bool adding: false
                property bool confirming: false
                RowLayout {
                    Layout.fillWidth: true
                    Label {
                        Layout.fillWidth: true
                        text: qsTr("Word Fixes")
                    }
                    Label {
                        objectName: "wordFixesCount"
                        text: backend.wordFixes.length
                        color: theme.colors.muted
                    }
                }
                Repeater {
                    model: backend.wordFixes
                    delegate: RowLayout {
                        required property var modelData
                        required property int index
                        Layout.fillWidth: true
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 0
                            Label {
                                text: modelData.meant
                                elide: Text.ElideRight
                                Layout.fillWidth: true
                            }
                            Label {
                                text: qsTr("Heard as “%1”").arg(modelData.heard)
                                color: theme.colors.muted
                                font.pixelSize: 12
                                elide: Text.ElideRight
                                Layout.fillWidth: true
                            }
                        }
                        Button {
                            objectName: "wordFixRemove-" + index
                            text: qsTr("Remove")
                            flat: true
                            onClicked: backend.removeWordFix(modelData.heard)
                        }
                    }
                }
                RowLayout {
                    visible: fixes.adding
                    Layout.fillWidth: true
                    TextField {
                        id: heardField
                        objectName: "wordFixHeard"
                        Layout.fillWidth: true
                        placeholderText: qsTr("Heard as")
                    }
                    TextField {
                        id: meantField
                        objectName: "wordFixMeant"
                        Layout.fillWidth: true
                        placeholderText: qsTr("Write it as")
                        onAccepted: saveFix.clicked()
                    }
                    Button {
                        id: saveFix
                        objectName: "wordFixSave"
                        text: qsTr("Save")
                        enabled: heardField.text.trim().length > 0 && meantField.text.trim().length > 0
                        onClicked: {
                            if (backend.addWordFix(heardField.text, meantField.text)) {
                                heardField.text = ""
                                meantField.text = ""
                                fixes.adding = false
                            }
                        }
                    }
                }
                RowLayout {
                    Button {
                        objectName: "wordFixAdd"
                        visible: !fixes.adding
                        text: qsTr("Add Word Fix…")
                        onClicked: { fixes.adding = true; heardField.forceActiveFocus() }
                    }
                    Button {
                        objectName: "wordFixesRemoveAll"
                        visible: backend.wordFixes.length > 0
                        text: fixes.confirming ? qsTr("Remove All %n Word Fixes", "", backend.wordFixes.length) : qsTr("Remove All Word Fixes…")
                        onClicked: {
                            if (fixes.confirming) {
                                backend.removeAllWordFixes()
                                fixes.confirming = false
                            } else {
                                fixes.confirming = true
                            }
                        }
                    }
                }
                Label {
                    objectName: "wordFixesNote"
                    Layout.fillWidth: true
                    color: theme.colors.muted
                    font.pixelSize: 12
                    wrapMode: Text.Wrap
                    text: backend.wordFixes.length === 0
                          ? qsTr("When a word keeps coming out wrong, add a fix: Lookout writes it your way from then on. Bot names, Hermes and Claude Code are always spelt right, and “uh” and “um” are left out.")
                          : qsTr("Memos, dictation and Talk write these your way. Bot names, Hermes and Claude Code are always spelt right, and “uh” and “um” are left out.")
                }
            }
            LocalSwitch {
                objectName: "voiceSendOnRelease"
                label: qsTr("Send Memo on Release")
                note: backend.memo.sendOnRelease
                      ? qsTr("Voice memos: hold the mic to record, let go to send. Click it to record hands-free.")
                      : qsTr("Voice memos: hold the mic to record, let go to play it back before you send. Click it to record hands-free.")
                on: backend.memo.sendOnRelease
                onToggled: (on) => backend.memo.sendOnRelease = on
            }

            Label {
                objectName: "voiceError"
                Layout.fillWidth: true
                Layout.topMargin: 16
                visible: page.voice.error.length > 0
                text: qsTr("Couldn’t read this bot’s voice settings. %1").arg(page.voice.error)
                color: theme.colors.red
                wrapMode: Text.Wrap
            }
            BusyIndicator {
                visible: !page.voice.loaded && page.voice.error.length === 0
                running: visible
            }

            Heading { text: qsTr("SPEECH TO TEXT"); visible: page.voice.loaded }
            Repeater {
                model: page.voice.transcription
                delegate: Setting {}
            }

            Heading { text: qsTr("TEXT TO SPEECH") }
            LocalSwitch {
                objectName: "voiceReadReplies"
                label: qsTr("Read Replies Aloud")
                note: qsTr("Speaks each new reply in the chat on screen in the gateway's voice. Set on this computer only.")
                on: backend.readRepliesAloud
                onToggled: (on) => backend.readRepliesAloud = on
            }
            Repeater {
                model: page.voice.speech
                delegate: Setting {}
            }
            Repeater {
                model: page.voice.loaded ? [page.voice.messagingReplies] : []
                delegate: Setting {}
            }

            RowLayout {
                objectName: "voiceSaveError"
                Layout.fillWidth: true
                Layout.topMargin: 12
                visible: page.voice.saveError.length > 0
                Label {
                    Layout.fillWidth: true
                    text: page.voice.saveError
                    color: theme.colors.red
                    wrapMode: Text.Wrap
                }
                Button {
                    objectName: "voiceRetry"
                    font.capitalization: Font.MixedCase
                    text: qsTr("Try Again")
                    onClicked: page.voice.retry()
                }
            }
            Label {
                Layout.topMargin: 8
                visible: page.voice.saving
                text: qsTr("Saving…")
                color: theme.colors.muted
            }
            Item { Layout.preferredHeight: 24 }
        }
    }
}
