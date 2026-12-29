// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Settings › Providers (HQ's provider manager): the providers you have, each with its switch (off: in no model menu),
// Rename and Remove, and Add Provider for a built-in provider's key.
Item {
    id: page
    objectName: "providersView"
    readonly property var providers: backend.providers

    Dialog {
        id: renameDialog
        objectName: "providerRename"
        property string providerId: ""
        function ask(id, name) {
            providerId = id
            renameField.text = name
            open()
        }
        onOpened: {
            renameField.forceActiveFocus()
            renameField.selectAll()
        }
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: 400
        modal: true
        title: qsTr("Rename Provider")
        background: Rectangle { color: theme.background; border.color: theme.colors.selection; radius: theme.radius }
        contentItem: ColumnLayout {
            spacing: 8
            TextField {
                id: renameField
                objectName: "providerRenameField"
                Layout.fillWidth: true
                selectByMouse: true
                onAccepted: renameGo.clicked()
            }
            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: theme.colors.muted
                font.pixelSize: 12
                text: qsTr("The name in Lookout’s model menus. Leave it empty for the one Hermes uses.")
            }
            RowLayout {
                Layout.alignment: Qt.AlignRight
                Button { flat: true; font.capitalization: Font.MixedCase; text: qsTr("Cancel"); onClicked: renameDialog.close() }
                Button {
                    id: renameGo
                    objectName: "providerRenameGo"
                    font.capitalization: Font.MixedCase
                    text: qsTr("Rename")
                    onClicked: {
                        renameDialog.close()
                        page.providers.rename(renameDialog.providerId, renameField.text)
                    }
                }
            }
        }
    }

    // Remove asks first: bots that use it stop working.
    Dialog {
        id: removeDialog
        objectName: "providerRemove"
        property string providerId: ""
        property string name: ""
        function ask(id, name) {
            providerId = id
            removeDialog.name = name
            open()
        }
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: 420
        modal: true
        title: qsTr("Remove %1?").arg(name)
        background: Rectangle { color: theme.background; border.color: theme.colors.selection; radius: theme.radius }
        contentItem: ColumnLayout {
            spacing: 12
            Label {
                objectName: "providerRemoveMessage"
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: removeDialog.providerId.length > 0 ? page.providers.removeMessage(removeDialog.providerId) : ""
            }
            RowLayout {
                Layout.alignment: Qt.AlignRight
                Button { flat: true; font.capitalization: Font.MixedCase; text: qsTr("Cancel"); onClicked: removeDialog.close() }
                Button {
                    objectName: "providerRemoveYes"
                    font.capitalization: Font.MixedCase
                    text: qsTr("Remove")
                    palette.buttonText: theme.colors.red
                    onClicked: {
                        removeDialog.close()
                        page.providers.remove(removeDialog.providerId)
                    }
                }
            }
        }
    }

    // Sign In: open the provider's page, type the code shown there or paste back the one it gives, and Hermes takes
    // it from there. Closing the sheet first ends the sign-in on the gateway.
    Dialog {
        id: signInDialog
        objectName: "providerSignInSheet"
        function ask(id) {
            signInCodeField.text = ""
            page.providers.startSignIn(id)
            open()
        }
        Connections {
            target: page.providers
            function onSignedIn(name) { signInDialog.close() }
        }
        onClosed: {
            signInCodeField.text = ""
            if (page.providers.signInId.length > 0)
                page.providers.cancelSignIn()
        }
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: 460
        modal: true
        title: qsTr("Sign In to %1").arg(page.providers.signInName)
        background: Rectangle { color: theme.background; border.color: theme.colors.selection; radius: theme.radius }
        contentItem: ColumnLayout {
            spacing: 8
            Label {
                objectName: "providerSignInError"
                visible: text.length > 0
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: theme.colors.red
                text: page.providers.signInError
            }
            Label {
                visible: page.providers.signInPhase === "starting"
                text: qsTr("Starting the sign-in…")
                color: theme.colors.muted
            }
            Button {
                objectName: "providerSignInOpen"
                visible: page.providers.signInLink.length > 0 && page.providers.signInPhase !== "failed"
                font.capitalization: Font.MixedCase
                text: qsTr("Open Sign-In Page")
                onClicked: Qt.openUrlExternally(page.providers.signInLink)
            }
            RowLayout {
                visible: page.providers.signInCode.length > 0 && page.providers.signInPhase !== "failed"
                Label { text: qsTr("Code to type there"); color: theme.colors.muted }
                Label { objectName: "providerSignInUserCode"; text: page.providers.signInCode; font.family: "monospace"; font.bold: true }
                Button {
                    flat: true
                    font.capitalization: Font.MixedCase
                    text: qsTr("Copy")
                    onClicked: page.providers.copy(page.providers.signInCode)
                }
            }
            // A browser sign-in may end on a page with a code to paste back here.
            ColumnLayout {
                visible: page.providers.signInFlow === "pkce" && (page.providers.signInPhase === "waiting" || page.providers.signInPhase === "submitting")
                Layout.fillWidth: true
                TextField {
                    id: signInCodeField
                    objectName: "providerSignInCode"
                    Layout.fillWidth: true
                    selectByMouse: true
                    font.family: "monospace"
                    placeholderText: qsTr("Paste the code or the address it ends on")
                    onAccepted: signInGo.clicked()
                }
                Button {
                    id: signInGo
                    objectName: "providerSignInSubmit"
                    font.capitalization: Font.MixedCase
                    text: page.providers.signInPhase === "submitting" ? qsTr("Finishing…") : qsTr("Finish Signing In")
                    enabled: signInCodeField.text.trim().length > 0 && page.providers.signInPhase === "waiting"
                    onClicked: page.providers.submitSignInCode(signInCodeField.text)
                }
            }
            Label {
                visible: page.providers.signInPhase === "waiting" || page.providers.signInPhase === "submitting"
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                font.pixelSize: 12
                color: theme.colors.muted
                text: page.providers.signInFlow === "pkce"
                      ? qsTr("When the page sends you back to your gateway, this finishes by itself. If it shows a code instead, paste it above.")
                      : qsTr("Type the code on that page. This finishes by itself once you approve it there.")
            }
            RowLayout {
                Layout.alignment: Qt.AlignRight
                Button {
                    objectName: "providerSignInClose"
                    flat: true
                    font.capitalization: Font.MixedCase
                    text: page.providers.signInPhase === "failed" ? qsTr("Close") : qsTr("Cancel")
                    onClicked: signInDialog.close()
                }
            }
        }
    }

    // Your own endpoint (HQ's Your Providers): an OpenAI-compatible service, with Test Connection before Save. A key
    // typed here goes to the gateway, which keeps it in its .env, and the field is cleared.
    Dialog {
        id: endpointDialog
        objectName: "endpointEditor"
        property string endpointId: ""
        property bool hasKey: false
        property var models: []
        property var problems: ({})
        function ask(id) {
            const d = page.providers.endpointDraft(id)
            endpointId = d.id
            hasKey = d.hasKey
            models = d.models
            problems = ({})
            endpointName.text = d.name
            endpointAddress.text = d.baseUrl
            endpointModel.editText = d.model
            endpointMode.currentIndex = Math.max(0, page.providers.modeChoices.findIndex(c => c.value === d.mode))
            endpointContext.text = d.context
            endpointKey.text = ""
            endpointRemoveKey.checked = false
            page.providers.clearEndpointForm()
            open()
        }
        function current() {
            return {"id": endpointId, "name": endpointName.text, "baseUrl": endpointAddress.text, "model": endpointModel.editText,
                    "mode": page.providers.modeChoices[Math.max(0, endpointMode.currentIndex)].value, "context": endpointContext.text,
                    "key": endpointKey.text, "removeKey": endpointRemoveKey.checked}
        }
        Connections {
            target: page.providers
            function onEndpointSaved(name) { endpointDialog.close() }
            function onEndpointChanged() {
                const t = page.providers.tested
                if (!t.ok)
                    return
                const merged = endpointDialog.models.slice()
                for (const m of t.models)
                    if (merged.indexOf(m) < 0)
                        merged.push(m)
                endpointDialog.models = merged
                if (t.address.length > 0)
                    endpointAddress.text = t.address
                if (endpointModel.editText.trim().length === 0 && t.models.length > 0)
                    endpointModel.editText = t.models[0]
            }
        }
        onOpened: endpointName.forceActiveFocus()
        onClosed: {
            endpointKey.text = ""
            page.providers.clearEndpointForm()
        }
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: 480
        modal: true
        title: endpointId.length > 0 ? qsTr("Edit %1").arg(endpointName.text) : qsTr("Add Your Own Provider")
        background: Rectangle { color: theme.background; border.color: theme.colors.selection; radius: theme.radius }
        contentItem: ColumnLayout {
            spacing: 4
            Label { text: qsTr("Name"); font.pixelSize: 12; color: theme.colors.muted }
            TextField { id: endpointName; objectName: "endpointName"; Layout.fillWidth: true; selectByMouse: true; placeholderText: qsTr("Home Server") }
            Label { objectName: "endpointNameProblem"; visible: text.length > 0; text: endpointDialog.problems.name || ""; color: theme.colors.red; font.pixelSize: 12 }
            Label { text: qsTr("Address"); font.pixelSize: 12; color: theme.colors.muted }
            RowLayout {
                Layout.fillWidth: true
                TextField {
                    id: endpointAddress
                    objectName: "endpointAddress"
                    Layout.fillWidth: true
                    selectByMouse: true
                    placeholderText: "http://192.168.1.5:8080/v1"
                }
                Button {
                    objectName: "endpointTest"
                    font.capitalization: Font.MixedCase
                    text: page.providers.testing ? qsTr("Testing…") : qsTr("Test Connection")
                    enabled: !page.providers.testing && endpointAddress.text.trim().length > 0 && backend.status === "connected"
                    onClicked: {
                        endpointDialog.problems = ({})
                        const found = page.providers.checkEndpoint(endpointDialog.current())
                        if (found.address) {
                            endpointDialog.problems = {"address": found.address}
                            return
                        }
                        page.providers.testEndpoint(endpointDialog.current())
                    }
                }
            }
            Label { objectName: "endpointAddressProblem"; visible: text.length > 0; Layout.fillWidth: true; wrapMode: Text.Wrap; text: endpointDialog.problems.address || ""; color: theme.colors.red; font.pixelSize: 12 }
            Label {
                objectName: "endpointTested"
                visible: text.length > 0
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                font.pixelSize: 12
                color: page.providers.tested.ok ? theme.colors.green : theme.colors.red
                text: page.providers.tested.message || ""
            }
            Label { text: qsTr("Default model"); font.pixelSize: 12; color: theme.colors.muted }
            ComboBox {
                id: endpointModel
                objectName: "endpointModel"
                Layout.fillWidth: true
                editable: true
                model: endpointDialog.models
            }
            Label { objectName: "endpointModelProblem"; visible: text.length > 0; Layout.fillWidth: true; wrapMode: Text.Wrap; text: endpointDialog.problems.model || ""; color: theme.colors.red; font.pixelSize: 12 }
            GridLayout {
                columns: 2
                Layout.fillWidth: true
                Label { text: qsTr("How it connects"); font.pixelSize: 12; color: theme.colors.muted }
                ComboBox {
                    id: endpointMode
                    objectName: "endpointMode"
                    Layout.fillWidth: true
                    model: page.providers.modeChoices
                    textRole: "label"
                }
                Label { text: qsTr("Context window"); font.pixelSize: 12; color: theme.colors.muted }
                TextField {
                    id: endpointContext
                    objectName: "endpointContext"
                    Layout.fillWidth: true
                    selectByMouse: true
                    placeholderText: qsTr("Automatic")
                    inputMethodHints: Qt.ImhDigitsOnly
                }
            }
            Label { objectName: "endpointContextProblem"; visible: text.length > 0; text: endpointDialog.problems.context || ""; color: theme.colors.red; font.pixelSize: 12 }
            Label { text: qsTr("API key"); font.pixelSize: 12; color: theme.colors.muted }
            TextField {
                id: endpointKey
                objectName: "endpointKey"
                Layout.fillWidth: true
                echoMode: TextInput.Password
                selectByMouse: true
                enabled: !endpointRemoveKey.checked
                placeholderText: endpointDialog.hasKey ? qsTr("Saved. Type a new one to replace it.") : qsTr("Optional")
            }
            CheckBox {
                id: endpointRemoveKey
                objectName: "endpointRemoveKey"
                visible: endpointDialog.hasKey
                text: qsTr("Remove the saved key")
            }
            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                font.pixelSize: 12
                color: theme.colors.muted
                text: qsTr("Hermes keeps the key on your gateway. Lookout never stores it.")
            }
            Label {
                objectName: "endpointError"
                visible: text.length > 0
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: theme.colors.red
                text: page.providers.endpointError
            }
            RowLayout {
                Layout.alignment: Qt.AlignRight
                Button { flat: true; font.capitalization: Font.MixedCase; text: qsTr("Cancel"); onClicked: endpointDialog.close() }
                Button {
                    objectName: "endpointSave"
                    font.capitalization: Font.MixedCase
                    text: page.providers.savingEndpoint ? qsTr("Saving…") : qsTr("Save")
                    enabled: !page.providers.savingEndpoint && backend.status === "connected"
                    onClicked: {
                        const draft = endpointDialog.current()
                        endpointDialog.problems = page.providers.checkEndpoint(draft)
                        if (Object.keys(endpointDialog.problems).length === 0)
                            page.providers.saveEndpoint(draft)
                    }
                }
            }
        }
    }

    // Add Provider: a built-in provider's key, typed once and saved on the gateway.
    Dialog {
        id: addDialog
        objectName: "providerAdd"
        readonly property var choice: page.providers.addable.length > 0 ? page.providers.addable[Math.max(0, addChoice.currentIndex)] : null
        function ask() {
            addChoice.currentIndex = 0
            addKey.text = ""
            open()
        }
        onOpened: addKey.forceActiveFocus()
        Connections {
            target: page.providers
            function onAdded() { addDialog.close() }
        }
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: 440
        modal: true
        title: qsTr("Add Provider")
        background: Rectangle { color: theme.background; border.color: theme.colors.selection; radius: theme.radius }
        contentItem: ColumnLayout {
            spacing: 8
            Label {
                visible: page.providers.addable.length === 0
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: qsTr("Every provider built into Hermes already has a key.")
            }
            ComboBox {
                id: addChoice
                objectName: "providerAddChoice"
                visible: page.providers.addable.length > 0
                Layout.fillWidth: true
                model: page.providers.addable.map(p => p.name)
            }
            Label {
                visible: addDialog.choice !== null && addDialog.choice.description.length > 0
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: theme.colors.muted
                text: addDialog.choice ? addDialog.choice.description : ""
            }
            TextField {
                id: addKey
                objectName: "providerAddKey"
                visible: page.providers.addable.length > 0
                Layout.fillWidth: true
                echoMode: TextInput.Password
                placeholderText: addDialog.choice ? addDialog.choice.key : ""
                selectByMouse: true
                onAccepted: if (addGo.enabled) addGo.clicked()
            }
            Label {
                visible: page.providers.addable.length > 0
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: theme.colors.muted
                font.pixelSize: 12
                text: qsTr("The key is saved on your gateway. Lookout doesn’t keep it.")
            }
            RowLayout {
                Layout.fillWidth: true
                Button {
                    objectName: "providerGetKey"
                    visible: addDialog.choice !== null && addDialog.choice.url.startsWith("https://")
                    flat: true
                    font.capitalization: Font.MixedCase
                    text: qsTr("Get a Key")
                    onClicked: Qt.openUrlExternally(addDialog.choice.url)
                }
                Item { Layout.fillWidth: true }
                Button { flat: true; font.capitalization: Font.MixedCase; text: qsTr("Cancel"); onClicked: addDialog.close() }
                Button {
                    id: addGo
                    objectName: "providerAddGo"
                    visible: page.providers.addable.length > 0
                    font.capitalization: Font.MixedCase
                    text: page.providers.busy ? qsTr("Adding…") : qsTr("Add")
                    enabled: addKey.text.trim().length > 0 && !page.providers.busy && backend.status === "connected"
                    onClicked: page.providers.addKey(addDialog.choice.key, addKey.text)
                }
            }
        }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 4
        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: 8
            Layout.rightMargin: 16
            Layout.topMargin: 8
            Button {
                objectName: "providersBack"
                flat: true
                font.capitalization: Font.MixedCase
                text: "‹  " + qsTr("Settings")
                onClicked: backend.settings.back()
            }
            Item { Layout.fillWidth: true }
            Button {
                objectName: "providerOwnButton"
                flat: true
                font.capitalization: Font.MixedCase
                text: "+  " + qsTr("Add Your Own")
                enabled: page.providers.loaded && backend.status === "connected"
                onClicked: endpointDialog.ask("")
            }
            Button {
                objectName: "providerAddButton"
                flat: true
                font.capitalization: Font.MixedCase
                text: "+  " + qsTr("Add Provider")
                enabled: page.providers.loaded && backend.status === "connected"
                onClicked: addDialog.ask()
            }
        }
        Label {
            objectName: "providersError"
            visible: page.providers.error.length > 0
            Layout.leftMargin: 16
            Layout.rightMargin: 16
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            color: theme.colors.red
            text: qsTr("Couldn’t Load Providers") + "\n" + page.providers.error
        }
        Label {
            visible: !page.providers.loaded
            Layout.leftMargin: 16
            text: qsTr("Loading providers…")
            color: theme.colors.muted
        }
        ListView {
            objectName: "providersList"
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            model: page.providers.rows
            delegate: RowLayout {
                required property var modelData
                required property int index
                objectName: "providerRow-" + index
                width: ListView.view.width - 24
                x: 16
                height: implicitHeight + 16
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 0
                    Label { objectName: "providerName"; text: modelData.name; font.bold: true; opacity: modelData.off ? 0.6 : 1 }
                    // Its sign-in went stale: why, and what to run to sign in again.
                    Label {
                        objectName: "providerWarn"
                        visible: modelData.warn.length > 0
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        font.pixelSize: 12
                        color: theme.colors.orange
                        text: modelData.warn
                    }
                    RowLayout {
                        visible: modelData.cli.length > 0
                        Label { objectName: "providerCli"; text: modelData.cli; font.family: "monospace"; font.pixelSize: 12 }
                        Button {
                            objectName: "providerCopyCli"
                            flat: true
                            font.capitalization: Font.MixedCase
                            text: qsTr("Copy")
                            onClicked: page.providers.copy(modelData.cli)
                        }
                        Button {
                            objectName: "providerRecheck"
                            flat: true
                            font.capitalization: Font.MixedCase
                            text: page.providers.rechecking === modelData.id ? qsTr("Checking…") : qsTr("Check Again")
                            enabled: page.providers.rechecking.length === 0 && backend.status === "connected"
                            onClicked: page.providers.recheck(modelData.id)
                        }
                    }
                    Label {
                        objectName: "providerLine"
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        font.pixelSize: 12
                        color: modelData.none ? theme.colors.orange : theme.colors.muted
                        text: modelData.count + " · " + modelData.source
                    }
                }
                Button {
                    objectName: "providerEditButton-" + index
                    visible: modelData.own
                    flat: true
                    font.capitalization: Font.MixedCase
                    text: qsTr("Edit")
                    enabled: backend.status === "connected"
                    onClicked: endpointDialog.ask(modelData.endpointId)
                }
                Button {
                    objectName: "providerDefaultButton-" + index
                    visible: modelData.own && !modelData.isDefault
                    flat: true
                    font.capitalization: Font.MixedCase
                    text: qsTr("Make Default")
                    enabled: !page.providers.busy && backend.status === "connected"
                    onClicked: page.providers.makeDefault(modelData.endpointId)
                }
                Button {
                    objectName: "providerRenameButton-" + index
                    flat: true
                    font.capitalization: Font.MixedCase
                    text: qsTr("Rename")
                    // Your own endpoint goes by the name it has on the gateway.
                    visible: !modelData.own
                    onClicked: renameDialog.ask(modelData.id, modelData.name)
                }
                Button {
                    objectName: "providerRemoveButton-" + index
                    flat: true
                    font.capitalization: Font.MixedCase
                    text: qsTr("Remove")
                    enabled: modelData.removable && !page.providers.busy && backend.status === "connected"
                    onClicked: removeDialog.ask(modelData.id, modelData.name)
                }
                Switch {
                    objectName: "providerSwitch-" + index
                    checked: !modelData.off
                    onToggled: {
                        const wanted = checked
                        checked = Qt.binding(() => !modelData.off)
                        page.providers.setOn(modelData.id, wanted)
                    }
                }
            }
            footer: Column {
                width: ListView.view.width
                spacing: 4
                Label {
                    objectName: "providersOnOff"
                    visible: text.length > 0
                    width: parent.width
                    horizontalAlignment: Text.AlignHCenter
                    topPadding: 12
                    text: page.providers.onOff
                    color: theme.colors.muted
                    font.pixelSize: 12
                }
                // Accounts Hermes can sign in to and isn't yet (HQ's provider sign-in).
                Label {
                    visible: page.providers.signIns.length > 0
                    x: 16
                    topPadding: 16
                    text: qsTr("Sign In to a Provider")
                    font.bold: true
                }
                Repeater {
                    model: page.providers.signIns
                    delegate: RowLayout {
                        required property var modelData
                        required property int index
                        objectName: "providerSignInRow-" + modelData.id
                        x: 16
                        width: parent.width - 40
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 0
                            Label { text: modelData.name; font.bold: true }
                            Label {
                                Layout.fillWidth: true
                                wrapMode: Text.Wrap
                                font.pixelSize: 12
                                color: theme.colors.muted
                                text: modelData.flow === "external" ? (modelData.cli.length > 0 ? qsTr("Signs in on your gateway’s computer: %1").arg(modelData.cli)
                                                                                                  : qsTr("Signs in on your gateway’s computer."))
                                                                    : qsTr("Not signed in")
                            }
                        }
                        Button {
                            objectName: "providerCopySignIn-" + modelData.id
                            visible: modelData.flow === "external" && modelData.cli.length > 0
                            flat: true
                            font.capitalization: Font.MixedCase
                            text: qsTr("Copy")
                            onClicked: page.providers.copy(modelData.cli)
                        }
                        Button {
                            objectName: "providerSignIn-" + modelData.id
                            visible: modelData.flow !== "external"
                            flat: true
                            font.capitalization: Font.MixedCase
                            text: qsTr("Sign In…")
                            enabled: backend.status === "connected"
                            onClicked: signInDialog.ask(modelData.id)
                        }
                    }
                }
            }
        }
        Label {
            Layout.leftMargin: 16
            Layout.rightMargin: 16
            Layout.bottomMargin: 12
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            color: theme.colors.muted
            font.pixelSize: 12
            text: qsTr("A provider that’s off is in no model menu here. Renaming changes only the name Lookout shows.")
        }
    }
}
