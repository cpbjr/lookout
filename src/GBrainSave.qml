// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Save to GBrain (HQ 2's GBrainSave): the words to keep, which you can change first, kept Private unless you share
// them. Private keeps a fact from the bot's recall; Shared lets agents on the same knowledge base recall it. People
// who can open the database can read either.
Dialog {
    id: sheet
    objectName: "gbrainSave"
    parent: Overlay.overlay
    anchors.centerIn: parent
    modal: true
    width: Math.min(parent ? parent.width - 40 : 560, 560)
    title: qsTr("Save to GBrain")
    readonly property var brain: backend.gbrain
    property string profile: ""
    property bool busy: false
    property bool done: false
    property string problem: ""
    readonly property string fact: words.text.trim()
    signal savedFact()

    function ask(bot, text) {
        profile = bot
        words.text = text
        shared.checked = false
        busy = false
        done = false
        problem = ""
        brain.prepare(bot)
        open()
        words.forceActiveFocus()
    }
    readonly property string blocker: brain.loading ? ""
        : brain.status.ready !== true ? (brain.error.length > 0 ? brain.error : qsTr("This knowledge base is unavailable."))
        : brain.status.canSave !== true ? qsTr("Update the GBrain add-on to save private facts.") : ""

    Connections {
        target: sheet.brain
        function onSaved(ok, said) {
            if (!sheet.busy)
                return
            sheet.busy = false
            sheet.done = ok
            sheet.problem = ok ? "" : said
            if (ok)
                sheet.savedFact()
        }
    }

    footer: DialogButtonBox {
        Button {
            objectName: "gbrainSaveCancel"
            visible: !sheet.done
            text: qsTr("Cancel")
            enabled: !sheet.busy
            DialogButtonBox.buttonRole: DialogButtonBox.RejectRole
        }
        Button {
            objectName: "gbrainSaveButton"
            text: sheet.done ? qsTr("Done") : qsTr("Save")
            highlighted: true
            enabled: sheet.done || (!sheet.busy && sheet.blocker.length === 0 && sheet.fact.length > 0 && sheet.fact.length <= 2000)
            onClicked: {
                if (sheet.done)
                    return sheet.close()
                sheet.busy = true
                sheet.problem = ""
                sheet.brain.saveFact(sheet.profile, sheet.fact, shared.checked ? "world" : "private")
            }
        }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 8
        ScrollView {
            Layout.fillWidth: true
            Layout.preferredHeight: 140
            TextArea {
                id: words
                objectName: "gbrainSaveWords"
                wrapMode: TextEdit.Wrap
                readOnly: sheet.busy || sheet.done
                selectByMouse: true
            }
        }
        Label {
            Layout.fillWidth: true
            visible: sheet.fact.length > 2000
            color: theme.colors.red
            text: qsTr("Up to 2,000 characters, Private or Shared.")
        }
        CheckBox {
            id: shared
            objectName: "gbrainSaveShared"
            enabled: !sheet.busy && !sheet.done
            text: qsTr("Share with agents on this knowledge base")
        }
        Label {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            color: theme.colors.muted
            text: shared.checked ? qsTr("Agents connected to this GBrain can recall it. People who can open the database can read it.")
                                 : qsTr("Kept from the bot's recall. People who can open the database can still read it.")
        }
        Label {
            objectName: "gbrainSaveProblem"
            Layout.fillWidth: true
            visible: text.length > 0
            wrapMode: Text.Wrap
            color: sheet.done ? theme.colors.muted : theme.colors.red
            text: sheet.done ? qsTr("Saved to GBrain") : sheet.problem.length > 0 ? sheet.problem : sheet.blocker
        }
    }
}
