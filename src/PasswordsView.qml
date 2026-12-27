// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Settings › Passwords (HQ's Passwords page): every secret by where it's kept. The vault on the gateway, the password
// managers there the bots may fill from, the keys in Hermes' settings, and what Lookout keeps on this computer.
Item {
    id: page
    objectName: "passwordsView"
    readonly property var p: backend.passwords
    readonly property bool online: backend.status === "connected"

    // Add to Vault: a login, a card or an address. What's typed goes to the gateway and the fields are cleared.
    Dialog {
        id: addDialog
        objectName: "vaultAdd"
        property string problem: ""
        readonly property string kind: ["login", "payment", "address"][Math.max(0, addKind.currentIndex)]
        function ask() {
            addKind.currentIndex = 0
            for (const field of [addLabel, addIdentifier, addPassword, addCardNumber, addCardName, addExpiry, addCvc, addPostal, addLine1, addCity, addCountry])
                field.text = ""
            addOrigin.text = "https://"
            problem = ""
            open()
        }
        function clear() {
            addPassword.text = ""
            addCvc.text = ""
            addCardNumber.text = ""
        }
        Connections {
            target: page.p
            function onAdded() {
                addDialog.clear()
                addDialog.close()
            }
        }
        onOpened: addLabel.forceActiveFocus()
        onClosed: clear()
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: 440
        modal: true
        title: qsTr("Add to Vault")
        background: Rectangle { color: theme.background; border.color: theme.colors.selection; radius: theme.radius }
        contentItem: ColumnLayout {
            spacing: 6
            ComboBox {
                id: addKind
                objectName: "vaultAddKind"
                Layout.fillWidth: true
                model: [qsTr("Login"), qsTr("Card"), qsTr("Address")]
            }
            TextField { id: addLabel; objectName: "vaultAddLabel"; Layout.fillWidth: true; selectByMouse: true; placeholderText: qsTr("Name, such as My Bank") }
            TextField { id: addOrigin; objectName: "vaultAddOrigin"; Layout.fillWidth: true; selectByMouse: true; placeholderText: qsTr("Website") }
            Label { text: qsTr("It’s filled only on this website."); font.pixelSize: 12; color: theme.colors.muted }
            ColumnLayout {
                visible: addDialog.kind === "login"
                Layout.fillWidth: true
                TextField { id: addIdentifier; objectName: "vaultAddIdentifier"; Layout.fillWidth: true; selectByMouse: true; placeholderText: qsTr("Email or username") }
                TextField { id: addPassword; objectName: "vaultAddPassword"; Layout.fillWidth: true; echoMode: TextInput.Password; placeholderText: qsTr("Password") }
            }
            ColumnLayout {
                visible: addDialog.kind === "payment"
                Layout.fillWidth: true
                TextField { id: addCardNumber; objectName: "vaultAddCardNumber"; Layout.fillWidth: true; inputMethodHints: Qt.ImhDigitsOnly; placeholderText: qsTr("Card number") }
                TextField { id: addCardName; objectName: "vaultAddCardName"; Layout.fillWidth: true; selectByMouse: true; placeholderText: qsTr("Name on card") }
                RowLayout {
                    Layout.fillWidth: true
                    TextField { id: addExpiry; objectName: "vaultAddExpiry"; Layout.fillWidth: true; placeholderText: qsTr("Expiry (MM/YY)") }
                    TextField { id: addCvc; objectName: "vaultAddCvc"; Layout.fillWidth: true; echoMode: TextInput.Password; placeholderText: qsTr("Security code") }
                }
            }
            ColumnLayout {
                visible: addDialog.kind === "address"
                Layout.fillWidth: true
                TextField { id: addLine1; objectName: "vaultAddLine1"; Layout.fillWidth: true; selectByMouse: true; placeholderText: qsTr("Street") }
                TextField { id: addCity; objectName: "vaultAddCity"; Layout.fillWidth: true; selectByMouse: true; placeholderText: qsTr("City") }
                TextField { id: addCountry; objectName: "vaultAddCountry"; Layout.fillWidth: true; selectByMouse: true; placeholderText: qsTr("Country") }
            }
            TextField {
                id: addPostal
                objectName: "vaultAddPostal"
                visible: addDialog.kind !== "login"
                Layout.fillWidth: true
                selectByMouse: true
                placeholderText: addDialog.kind === "payment" ? qsTr("Billing postal code") : qsTr("Postal code")
            }
            Label {
                objectName: "vaultAddProblem"
                visible: text.length > 0
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: theme.colors.red
                text: addDialog.problem.length > 0 ? addDialog.problem : page.p.failure
            }
            RowLayout {
                Layout.alignment: Qt.AlignRight
                Button { flat: true; font.capitalization: Font.MixedCase; text: qsTr("Cancel"); onClicked: addDialog.close() }
                Button {
                    objectName: "vaultAddSave"
                    font.capitalization: Font.MixedCase
                    text: page.p.busy ? qsTr("Saving…") : qsTr("Save")
                    enabled: !page.p.busy && page.online
                    onClicked: {
                        page.p.dismissFailure()
                        addDialog.problem = page.p.add(addDialog.kind, addLabel.text, addOrigin.text, {
                            "identifier": addIdentifier.text, "password": addPassword.text, "cardNumber": addCardNumber.text,
                            "cardName": addCardName.text, "expiry": addExpiry.text, "cvc": addCvc.text, "postal": addPostal.text,
                            "line1": addLine1.text, "city": addCity.text, "country": addCountry.text})
                    }
                }
            }
        }
    }

    Dialog {
        id: removeDialog
        objectName: "vaultRemove"
        property string itemId: ""
        property string name: ""
        function ask(id, name) {
            itemId = id
            removeDialog.name = name
            open()
        }
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: 400
        modal: true
        title: qsTr("Delete %1?").arg(name)
        background: Rectangle { color: theme.background; border.color: theme.colors.selection; radius: theme.radius }
        contentItem: ColumnLayout {
            spacing: 12
            Label { Layout.fillWidth: true; wrapMode: Text.Wrap; text: qsTr("Bots can’t fill it any more. This can’t be undone.") }
            RowLayout {
                Layout.alignment: Qt.AlignRight
                Button { flat: true; font.capitalization: Font.MixedCase; text: qsTr("Cancel"); onClicked: removeDialog.close() }
                Button {
                    objectName: "vaultRemoveYes"
                    font.capitalization: Font.MixedCase
                    text: qsTr("Delete")
                    palette.buttonText: theme.colors.red
                    onClicked: {
                        removeDialog.close()
                        page.p.remove(removeDialog.itemId)
                    }
                }
            }
        }
    }

    // Unlock: the master password goes to the gateway once and isn't kept.
    Dialog {
        id: unlockDialog
        objectName: "vaultUnlock"
        property string name: ""
        property string shown: ""
        function ask(name, shown) {
            unlockDialog.name = name
            unlockDialog.shown = shown
            unlockField.text = ""
            open()
        }
        Connections {
            target: page.p
            function onUnlocked() { unlockDialog.close() }
        }
        onOpened: unlockField.forceActiveFocus()
        onClosed: unlockField.text = ""
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: 400
        modal: true
        title: qsTr("Unlock %1").arg(shown)
        background: Rectangle { color: theme.background; border.color: theme.colors.selection; radius: theme.radius }
        contentItem: ColumnLayout {
            spacing: 8
            TextField {
                id: unlockField
                objectName: "vaultUnlockField"
                Layout.fillWidth: true
                echoMode: TextInput.Password
                placeholderText: qsTr("Master password")
                onAccepted: unlockGo.clicked()
            }
            Label {
                visible: text.length > 0
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: theme.colors.red
                text: page.p.failure
            }
            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                font.pixelSize: 12
                color: theme.colors.muted
                text: qsTr("It’s sent once to your gateway to unlock it, and never kept.")
            }
            RowLayout {
                Layout.alignment: Qt.AlignRight
                Button { flat: true; font.capitalization: Font.MixedCase; text: qsTr("Cancel"); onClicked: unlockDialog.close() }
                Button {
                    id: unlockGo
                    objectName: "vaultUnlockGo"
                    font.capitalization: Font.MixedCase
                    text: qsTr("Unlock")
                    enabled: unlockField.text.length > 0 && !page.p.busy && page.online
                    onClicked: {
                        page.p.dismissFailure()
                        page.p.unlock(unlockDialog.name, unlockField.text)
                        unlockField.text = ""
                    }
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
                objectName: "passwordsBack"
                flat: true
                font.capitalization: Font.MixedCase
                text: "‹  " + qsTr("Settings")
                onClicked: backend.settings.back()
            }
            Item { Layout.fillWidth: true }
            Button {
                objectName: "vaultAddButton"
                flat: true
                font.capitalization: Font.MixedCase
                text: "+  " + qsTr("Add to Vault")
                enabled: page.p.loaded && page.p.error.length === 0 && page.online
                onClicked: addDialog.ask()
            }
        }
        Label {
            visible: !page.p.loaded
            Layout.leftMargin: 16
            text: qsTr("Loading passwords…")
            color: theme.colors.muted
        }
        ScrollView {
            Layout.fillWidth: true
            Layout.fillHeight: true
            contentWidth: availableWidth
            visible: page.p.loaded
            ColumnLayout {
                width: parent.width
                spacing: 6

                Label { Layout.leftMargin: 16; Layout.topMargin: 8; text: qsTr("Logins, Cards & Addresses"); font.bold: true }
                Label {
                    Layout.fillWidth: true
                    Layout.leftMargin: 16
                    Layout.rightMargin: 16
                    wrapMode: Text.Wrap
                    font.pixelSize: 12
                    color: theme.colors.muted
                    text: qsTr("Your bots fill these in Hermes’ browser without ever seeing them. They’re kept encrypted on your gateway.")
                }
                Label {
                    objectName: "vaultError"
                    visible: page.p.error.length > 0
                    Layout.fillWidth: true
                    Layout.leftMargin: 16
                    Layout.rightMargin: 16
                    wrapMode: Text.Wrap
                    color: theme.colors.red
                    text: qsTr("Couldn’t Load Passwords") + "\n" + page.p.error
                }
                Label {
                    objectName: "vaultEmpty"
                    visible: page.p.error.length === 0 && page.p.count === 0
                    Layout.leftMargin: 16
                    color: theme.colors.muted
                    text: qsTr("Nothing saved yet.")
                }
                // In a Column, not straight in the layout: the rows are made again each time the page changes.
                Column {
                    Layout.fillWidth: true
                    Layout.leftMargin: 16
                    Layout.rightMargin: 16
                    spacing: 8
                    Repeater {
                        model: page.p.groups
                        delegate: Column {
                            required property var modelData
                            required property int index
                            objectName: "vaultGroup-" + modelData.kind
                            width: parent ? parent.width : 0
                            spacing: 2
                            Label { objectName: "vaultGroupTitle"; text: modelData.title; color: theme.colors.muted; font.pixelSize: 12 }
                            Repeater {
                                model: modelData.items
                                delegate: RowLayout {
                                    required property var modelData
                                    required property int index
                                    objectName: "vaultItem-" + modelData.id
                                    width: parent ? parent.width : 0
                                    ColumnLayout {
                                        Layout.fillWidth: true
                                        spacing: 0
                                        Label { objectName: "vaultItemLabel"; text: modelData.label; font.bold: true }
                                        Label {
                                            objectName: "vaultItemLine"
                                            visible: text.length > 0
                                            Layout.fillWidth: true
                                            elide: Text.ElideRight
                                            font.pixelSize: 12
                                            color: theme.colors.muted
                                            text: modelData.line
                                        }
                                    }
                                    Button {
                                        objectName: "vaultDelete-" + modelData.id
                                        flat: true
                                        font.capitalization: Font.MixedCase
                                        text: qsTr("Delete")
                                        enabled: page.online && !page.p.busy
                                        onClicked: removeDialog.ask(modelData.id, modelData.label)
                                    }
                                }
                            }
                        }
                    }
                }
                Label {
                    objectName: "vaultFailure"
                    visible: page.p.failure.length > 0 && !addDialog.visible && !unlockDialog.visible
                    Layout.fillWidth: true
                    Layout.leftMargin: 16
                    Layout.rightMargin: 16
                    wrapMode: Text.Wrap
                    color: theme.colors.red
                    text: page.p.failure
                }

                // Password managers on the gateway the bots may fill from.
                ColumnLayout {
                    objectName: "vaultManagers"
                    visible: page.p.managers.length > 0
                    Layout.fillWidth: true
                    Layout.leftMargin: 16
                    Layout.rightMargin: 16
                    Layout.topMargin: 12
                    Label { text: qsTr("Password Managers"); font.bold: true }
                    Label {
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        font.pixelSize: 12
                        color: theme.colors.muted
                        text: qsTr("Let bots fill logins from a password manager on your gateway. Its master password is sent once to unlock it and never kept.")
                    }
                    Column {
                        Layout.fillWidth: true
                        Repeater {
                            model: page.p.managers
                            delegate: RowLayout {
                                required property var modelData
                                required property int index
                                objectName: "vaultManager-" + modelData.name
                                width: parent ? parent.width : 0
                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 0
                                    Label { text: modelData.title; font.bold: true }
                                    Label {
                                        objectName: "vaultManagerLine"
                                        Layout.fillWidth: true
                                        wrapMode: Text.Wrap
                                        font.pixelSize: 12
                                        color: modelData.enabled && !modelData.unlocked ? theme.colors.orange : theme.colors.muted
                                        text: modelData.line
                                    }
                                }
                                Button {
                                    objectName: "vaultManagerUnlock-" + modelData.name
                                    flat: true
                                    font.capitalization: Font.MixedCase
                                    visible: modelData.installed && modelData.enabled
                                    text: modelData.unlocked ? qsTr("Lock") : qsTr("Unlock…")
                                    enabled: page.online && !page.p.busy
                                    onClicked: modelData.unlocked ? page.p.lock(modelData.name) : unlockDialog.ask(modelData.name, modelData.title)
                                }
                                Switch {
                                    objectName: "vaultManagerSwitch-" + modelData.name
                                    checked: modelData.enabled
                                    enabled: modelData.installed && page.online && !page.p.busy
                                    onToggled: {
                                        const wanted = checked
                                        checked = Qt.binding(() => modelData.enabled)
                                        page.p.setManagerOn(modelData.name, wanted)
                                    }
                                }
                            }
                        }
                    }
                }

                // The keys in Hermes' settings.
                ColumnLayout {
                    objectName: "vaultKeys"
                    Layout.fillWidth: true
                    Layout.leftMargin: 16
                    Layout.rightMargin: 16
                    Layout.topMargin: 12
                    Label { text: qsTr("Keys"); font.bold: true }
                    RowLayout {
                        Layout.fillWidth: true
                        Label { text: qsTr("Provider keys"); Layout.fillWidth: true }
                        Label { objectName: "vaultProviderKeys"; text: page.p.providerKeys; color: theme.colors.muted }
                        Button {
                            objectName: "vaultOpenProviders"
                            flat: true
                            font.capitalization: Font.MixedCase
                            text: qsTr("Providers") + "  ›"
                            onClicked: backend.settings.open("providers")
                        }
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        Label { text: qsTr("Tool keys"); Layout.fillWidth: true }
                        Label { objectName: "vaultToolKeys"; text: page.p.toolKeys; color: theme.colors.muted }
                    }
                    Label {
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        font.pixelSize: 12
                        color: theme.colors.muted
                        text: qsTr("Kept in Hermes’ settings on your gateway. Lookout never shows them.")
                    }
                }

                // What Lookout itself keeps.
                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.leftMargin: 16
                    Layout.rightMargin: 16
                    Layout.topMargin: 12
                    Label { text: qsTr("On This Computer"); font.bold: true }
                    Label {
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        font.pixelSize: 12
                        color: theme.colors.muted
                        text: qsTr("Each gateway’s sign-in is kept in your desktop’s keyring, never in Lookout’s own files.")
                    }
                }
                Item { implicitHeight: 12 }
            }
        }
    }
}
