// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Ask GBrain (HQ 2's GBrainAsk): a question for the bot to answer from its knowledge base. Add to Draft puts it in
// the message box with a request to link the sources it used; nothing is sent. Find Sources shows, first, what the
// bot may see: Shared facts and pages, never your private facts.
Dialog {
    id: sheet
    objectName: "gbrainAsk"
    parent: Overlay.overlay
    anchors.centerIn: parent
    modal: true
    width: Math.min(parent ? parent.width - 40 : 560, 560)
    height: Math.min(parent ? parent.height - 80 : 560, 560)
    title: qsTr("Ask GBrain")
    readonly property var brain: backend.gbrain
    readonly property var found: brain.sources
    readonly property bool asked: found.question !== undefined && found.question === question.text.trim()
    property string profile: ""
    signal addToDraft(string words)
    signal openSource(string slug, string sourceId)

    function ask(bot) {
        profile = bot
        question.text = ""
        brain.prepare(bot)
        open()
        question.forceActiveFocus()
    }

    footer: DialogButtonBox {
        Button {
            text: qsTr("Cancel")
            DialogButtonBox.buttonRole: DialogButtonBox.RejectRole
        }
        Button {
            objectName: "gbrainAskAdd"
            text: qsTr("Add to Draft")
            highlighted: true
            enabled: question.text.trim().length > 0 && sheet.brain.available
            onClicked: {
                sheet.addToDraft(question.text)
                sheet.close()
            }
        }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 8
        RowLayout {
            Layout.fillWidth: true
            TextField {
                id: question
                objectName: "gbrainAskQuestion"
                Layout.fillWidth: true
                maximumLength: 1000
                selectByMouse: true
                placeholderText: qsTr("What did we decide about the launch?")
                onAccepted: if (find.visible && find.enabled) find.clicked()
            }
            Button {
                id: find
                objectName: "gbrainAskFind"
                visible: sheet.brain.status.canAsk === true
                enabled: question.text.trim().length > 0
                text: qsTr("Find Sources")
                onClicked: sheet.brain.findSources(question.text)
            }
        }
        Label {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            color: theme.colors.muted
            text: qsTr("Adds this question and a request for sources to your draft. Read the whole draft before sending.")
        }
        Label {
            objectName: "gbrainAskProblem"
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            visible: text.length > 0
            color: theme.colors.muted
            text: sheet.brain.loading ? "" : !sheet.brain.available ? (sheet.brain.error.length > 0 ? sheet.brain.error : qsTr("This knowledge base is unavailable."))
                : sheet.brain.status.canAsk !== true ? qsTr("Update the GBrain add-on to preview sources here.")
                : sheet.asked && sheet.found.error ? sheet.found.error
                : sheet.asked && sheet.found.loading !== true && (sheet.found.results || []).length === 0 && (sheet.found.facts || []).length === 0
                    ? qsTr("No matching sources the bot can see. Try a name or keyword.") : ""
        }
        BusyIndicator {
            visible: sheet.asked && sheet.found.loading === true
            running: visible
            Layout.alignment: Qt.AlignHCenter
        }
        ListView {
            objectName: "gbrainAskSources"
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            visible: sheet.asked && sheet.found.loading !== true
            spacing: 2
            model: sheet.asked ? (sheet.found.facts || []).map(f => ({ kind: "fact", title: f.text, text: f.provenance || "" }))
                                 .concat((sheet.found.results || []).map(p => ({ kind: "page", title: p.title, text: p.text, slug: p.slug, sourceId: p.sourceId })))
                               : []
            delegate: ItemDelegate {
                required property var modelData
                required property int index
                objectName: "gbrainAskSource-" + index
                width: ListView.view.width
                enabled: modelData.kind === "page"
                onClicked: {
                    sheet.openSource(modelData.slug, modelData.sourceId || "")
                    sheet.close()
                }
                readonly property bool first: index === 0 || ListView.view.model[index - 1].kind !== modelData.kind
                contentItem: ColumnLayout {
                    spacing: 1
                    Label {
                        visible: first
                        text: modelData.kind === "fact" ? qsTr("Shared Facts") : qsTr("Sources in GBrain")
                        font.bold: true
                        color: theme.colors.muted
                    }
                    Label {
                        Layout.fillWidth: true
                        text: modelData.title
                        wrapMode: Text.Wrap
                        color: modelData.kind === "page" ? theme.accent : theme.foreground
                    }
                    Label {
                        Layout.fillWidth: true
                        visible: text.length > 0
                        text: modelData.text
                        elide: Text.ElideRight
                        font.pixelSize: 11
                        color: theme.colors.muted
                    }
                }
            }
        }
    }
}
