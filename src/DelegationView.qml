// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Settings › Subagents (HQ's Delegation Backend): how the open bot's subagents pick their model. Default, or with the
// Advanced Delegation plugin, Model routes (named models the agent picks from) or Profile routes (subagents run as one
// of your Hermes profiles).
Item {
    id: page
    objectName: "delegationView"
    readonly property var d: backend.delegation
    readonly property bool online: backend.status === "connected"

    // A model route, new or edited.
    Dialog {
        id: editor
        objectName: "routeEditor"
        property string original: ""
        property var problems: ({})
        property int fallbacks: 0
        property string endpoint: ""
        property var providers: []
        function ask(name) {
            const draft = page.d.draft(name)
            original = name
            problems = ({})
            fallbacks = draft.fallbacks
            endpoint = draft.endpoint
            routeName.text = draft.name
            routeDescription.text = draft.description
            const list = [{"slug": "", "name": qsTr("Choose a provider")}].concat(page.d.providerChoices())
            if (draft.provider.length > 0 && !list.some(p => p.slug === draft.provider))
                list.push({"slug": draft.provider, "name": draft.provider})
            providers = list
            routeProvider.currentIndex = Math.max(0, list.findIndex(p => p.slug === draft.provider))
            routeModel.editText = draft.model
            routeEffort.currentIndex = Math.max(0, page.d.effortChoices.findIndex(c => c.value === draft.effort))
            routeTier.currentIndex = Math.max(0, page.d.tierChoices.findIndex(c => c.value === draft.tier))
            routeNoFallbacks.checked = draft.noFallbacks
            open()
        }
        function current() {
            return {"name": routeName.text, "description": routeDescription.text,
                    "provider": providers.length > 0 ? providers[Math.max(0, routeProvider.currentIndex)].slug : "",
                    "model": routeModel.editText, "effort": page.d.effortChoices[Math.max(0, routeEffort.currentIndex)].value,
                    "tier": page.d.tierChoices[Math.max(0, routeTier.currentIndex)].value,
                    "noFallbacks": routeNoFallbacks.checked, "endpoint": endpoint}
        }
        onOpened: routeName.forceActiveFocus()
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: 460
        modal: true
        title: original.length > 0 ? qsTr("Edit Route") : qsTr("New Model Route")
        background: Rectangle { color: theme.background; border.color: theme.colors.selection; radius: theme.radius }
        contentItem: ColumnLayout {
            spacing: 6
            Label { text: qsTr("Name"); font.pixelSize: 12; color: theme.colors.muted }
            TextField {
                id: routeName
                objectName: "routeName"
                Layout.fillWidth: true
                selectByMouse: true
                placeholderText: "fast"
            }
            Label {
                objectName: "routeNameProblem"
                visible: text.length > 0
                text: editor.problems.name || ""
                color: theme.colors.red
                font.pixelSize: 12
            }
            Label { text: qsTr("Description"); font.pixelSize: 12; color: theme.colors.muted }
            TextField {
                id: routeDescription
                objectName: "routeDescription"
                Layout.fillWidth: true
                selectByMouse: true
                placeholderText: qsTr("What tasks should use this route")
            }
            Label {
                objectName: "routeDescriptionProblem"
                visible: text.length > 0
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: editor.problems.description || ""
                color: theme.colors.red
                font.pixelSize: 12
            }
            Label { text: qsTr("Provider"); font.pixelSize: 12; color: theme.colors.muted }
            ComboBox {
                id: routeProvider
                objectName: "routeProvider"
                Layout.fillWidth: true
                model: editor.providers
                textRole: "name"
                onActivated: routeModel.editText = ""
            }
            Label {
                objectName: "routeProviderProblem"
                visible: text.length > 0
                text: editor.problems.provider || ""
                color: theme.colors.red
                font.pixelSize: 12
            }
            Label { text: qsTr("Model"); font.pixelSize: 12; color: theme.colors.muted }
            ComboBox {
                id: routeModel
                objectName: "routeModel"
                Layout.fillWidth: true
                editable: true
                model: editor.providers.length > 0 ? page.d.modelChoices(editor.providers[Math.max(0, routeProvider.currentIndex)].slug).map(m => m.id) : []
            }
            Label {
                objectName: "routeModelProblem"
                visible: text.length > 0
                text: editor.problems.model || ""
                color: theme.colors.red
                font.pixelSize: 12
            }
            GridLayout {
                columns: 2
                Layout.fillWidth: true
                Label { text: qsTr("Reasoning effort"); font.pixelSize: 12; color: theme.colors.muted }
                ComboBox {
                    id: routeEffort
                    objectName: "routeEffort"
                    Layout.fillWidth: true
                    model: page.d.effortChoices
                    textRole: "label"
                }
                Label { text: qsTr("Speed"); font.pixelSize: 12; color: theme.colors.muted }
                ComboBox {
                    id: routeTier
                    objectName: "routeTier"
                    Layout.fillWidth: true
                    model: page.d.tierChoices
                    textRole: "label"
                }
            }
            CheckBox {
                id: routeNoFallbacks
                objectName: "routeNoFallbacks"
                visible: editor.fallbacks === 0
                text: qsTr("No fallback")
            }
            Label {
                objectName: "routeKept"
                visible: text.length > 0
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                font.pixelSize: 12
                color: theme.colors.muted
                text: [editor.fallbacks > 0 ? qsTr("Keeps its %n fallbacks.", "", editor.fallbacks) : "",
                       editor.endpoint.length > 0 ? qsTr("Keeps its own endpoint, %1.").arg(editor.endpoint) : ""].filter(t => t.length > 0).join(" ")
            }
            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                font.pixelSize: 12
                color: theme.colors.muted
                text: qsTr("The agent only sees the route’s name and description, never your keys or endpoints.")
            }
            RowLayout {
                Layout.alignment: Qt.AlignRight
                Button { flat: true; font.capitalization: Font.MixedCase; text: qsTr("Cancel"); onClicked: editor.close() }
                Button {
                    objectName: "routeSave"
                    font.capitalization: Font.MixedCase
                    text: qsTr("Save")
                    enabled: !page.d.busy && page.online
                    onClicked: {
                        const draft = editor.current()
                        editor.problems = page.d.check(editor.original, draft)
                        if (Object.keys(editor.problems).length === 0 && page.d.saveRoute(editor.original, draft))
                            editor.close()
                    }
                }
            }
        }
    }

    Dialog {
        id: routeDelete
        objectName: "routeDelete"
        property string name: ""
        function ask(name) {
            routeDelete.name = name
            open()
        }
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: 420
        modal: true
        title: qsTr("Delete %1?").arg(name)
        background: Rectangle { color: theme.background; border.color: theme.colors.selection; radius: theme.radius }
        contentItem: ColumnLayout {
            spacing: 12
            Label {
                objectName: "routeDeleteMessage"
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: routeDelete.name.length > 0 ? page.d.removeRouteMessage(routeDelete.name) : ""
            }
            RowLayout {
                Layout.alignment: Qt.AlignRight
                Button { flat: true; font.capitalization: Font.MixedCase; text: qsTr("Cancel"); onClicked: routeDelete.close() }
                Button {
                    objectName: "routeDeleteYes"
                    font.capitalization: Font.MixedCase
                    text: qsTr("Delete")
                    palette.buttonText: theme.colors.red
                    onClicked: {
                        routeDelete.close()
                        page.d.removeRoute(routeDelete.name)
                    }
                }
            }
        }
    }

    // When a subagent should pick this profile, in a line the agent reads.
    Dialog {
        id: describe
        objectName: "profileDescribe"
        property string name: ""
        function ask(name, text) {
            describe.name = name
            describeField.text = text
            open()
        }
        onOpened: describeField.forceActiveFocus()
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: 420
        modal: true
        title: name
        background: Rectangle { color: theme.background; border.color: theme.colors.selection; radius: theme.radius }
        contentItem: ColumnLayout {
            spacing: 8
            TextField {
                id: describeField
                objectName: "profileDescribeField"
                Layout.fillWidth: true
                selectByMouse: true
                placeholderText: qsTr("When should subagents pick this profile?")
                onAccepted: describeGo.clicked()
            }
            RowLayout {
                Layout.alignment: Qt.AlignRight
                Button { flat: true; font.capitalization: Font.MixedCase; text: qsTr("Cancel"); onClicked: describe.close() }
                Button {
                    id: describeGo
                    objectName: "profileDescribeGo"
                    font.capitalization: Font.MixedCase
                    text: qsTr("Save")
                    enabled: !page.d.busy && page.online
                    onClicked: {
                        describe.close()
                        page.d.describeProfile(describe.name, describeField.text)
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
                objectName: "delegationBack"
                flat: true
                font.capitalization: Font.MixedCase
                text: "‹  " + qsTr("Settings")
                onClicked: backend.settings.back()
            }
            Item { Layout.fillWidth: true }
            Button {
                objectName: "delegationReload"
                flat: true
                font.capitalization: Font.MixedCase
                text: qsTr("Check Again")
                enabled: page.online && !page.d.busy
                onClicked: page.d.load()
            }
        }
        Label {
            objectName: "delegationError"
            visible: page.d.error.length > 0
            Layout.leftMargin: 16
            Layout.rightMargin: 16
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            color: theme.colors.red
            text: qsTr("Couldn’t Load Subagent Routing") + "\n" + page.d.error
        }
        Label {
            visible: !page.d.loaded
            Layout.leftMargin: 16
            text: qsTr("Loading subagent routing…")
            color: theme.colors.muted
        }
        ScrollView {
            Layout.fillWidth: true
            Layout.fillHeight: true
            contentWidth: availableWidth
            visible: page.d.loaded && page.d.error.length === 0
            ColumnLayout {
                width: parent.width
                spacing: 6

                Label {
                    Layout.leftMargin: 16
                    Layout.topMargin: 8
                    text: qsTr("Delegation Backend")
                    font.bold: true
                }
                // The saved backend isn't running: subagents can't start until it is, or you switch back.
                Rectangle {
                    objectName: "delegationBlocked"
                    visible: page.d.blocked.length > 0
                    Layout.fillWidth: true
                    Layout.leftMargin: 16
                    Layout.rightMargin: 16
                    implicitHeight: blockedColumn.implicitHeight + 16
                    radius: theme.radius
                    color: theme.colors.selection
                    ColumnLayout {
                        id: blockedColumn
                        anchors.fill: parent
                        anchors.margins: 8
                        Label {
                            objectName: "delegationBlockedText"
                            Layout.fillWidth: true
                            wrapMode: Text.Wrap
                            color: theme.colors.orange
                            text: qsTr("%1 Subagents can’t start until this backend is back or you switch to Default.").arg(page.d.blocked)
                        }
                        Button {
                            objectName: "delegationUseDefault"
                            font.capitalization: Font.MixedCase
                            text: qsTr("Switch to Default")
                            enabled: page.online && !page.d.busy
                            onClicked: page.d.selectMode("default")
                        }
                    }
                }
                // In a Column, not straight in the layout: the rows are made again each time the page changes.
                Column {
                    Layout.fillWidth: true
                    Layout.leftMargin: 16
                    Layout.rightMargin: 16
                    Repeater {
                    model: page.d.modes
                    delegate: ColumnLayout {
                        required property var modelData
                        required property int index
                        objectName: "delegationMode-" + modelData.name
                        width: parent ? parent.width : 0
                        spacing: 0
                        RadioButton {
                            objectName: "delegationModeButton-" + modelData.name
                            text: modelData.title
                            checked: page.d.mode === modelData.name
                            enabled: modelData.available && page.online && !page.d.busy
                            onToggled: {
                                checked = Qt.binding(() => page.d.mode === modelData.name)
                                page.d.selectMode(modelData.name)
                            }
                        }
                        Label {
                            Layout.fillWidth: true
                            Layout.leftMargin: 32
                            wrapMode: Text.Wrap
                            font.pixelSize: 12
                            color: theme.colors.muted
                            text: modelData.reason.length > 0 ? modelData.blurb + " " + modelData.reason : modelData.blurb
                        }
                    }
                    }
                }
                Label {
                    Layout.fillWidth: true
                    Layout.leftMargin: 16
                    Layout.rightMargin: 16
                    wrapMode: Text.Wrap
                    font.pixelSize: 12
                    color: theme.colors.muted
                    text: qsTr("For %1’s subagents. A change applies to new chats; in a chat that’s running, use /delegation <mode> --now.").arg(page.d.scope.length > 0 ? page.d.scope : qsTr("your bot"))
                }

                // Model routes and Profile routes come with the Advanced Delegation plugin.
                ColumnLayout {
                    objectName: "delegationPlugin"
                    visible: page.d.pluginMissing
                    Layout.fillWidth: true
                    Layout.leftMargin: 16
                    Layout.rightMargin: 16
                    Layout.topMargin: 8
                    Label {
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        text: qsTr("Model routes and Profile routes need the official Advanced Delegation plugin. To install it, run this on your gateway, then restart Hermes:")
                    }
                    RowLayout {
                        Label { objectName: "delegationPluginCommand"; text: page.d.pluginCommand; font.family: "monospace"; font.pixelSize: 12 }
                        Button {
                            objectName: "delegationCopyCommand"
                            flat: true
                            font.capitalization: Font.MixedCase
                            text: qsTr("Copy")
                            onClicked: page.d.copy(page.d.pluginCommand)
                        }
                    }
                }

                // Model routes: named models the agent picks from by name and description.
                ColumnLayout {
                    objectName: "modelRoutes"
                    visible: page.d.mode === "model_map"
                    Layout.fillWidth: true
                    Layout.leftMargin: 16
                    Layout.rightMargin: 16
                    Layout.topMargin: 12
                    spacing: 4
                    RowLayout {
                        Layout.fillWidth: true
                        Label { text: qsTr("Model Routes"); font.bold: true }
                        Item { Layout.fillWidth: true }
                        Button {
                            objectName: "routeAdd"
                            flat: true
                            font.capitalization: Font.MixedCase
                            text: "+  " + qsTr("Add Model Route")
                            enabled: page.online && !page.d.busy
                            onClicked: editor.ask("")
                        }
                    }
                    Label {
                        objectName: "routesEmpty"
                        visible: page.d.routes.length === 0
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        color: theme.colors.muted
                        text: qsTr("No model routes yet. Add named routes, such as fast or deep, so subagents can pick the right model for each task.")
                    }
                    Column {
                        Layout.fillWidth: true
                        Repeater {
                        model: page.d.routes
                        delegate: RowLayout {
                            required property var modelData
                            required property int index
                            objectName: "routeRow-" + index
                            width: parent ? parent.width : 0
                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 0
                                Label {
                                    objectName: "routeTitle"
                                    font.bold: true
                                    text: modelData.isDefault ? modelData.name + "  ·  " + qsTr("Default") : modelData.name
                                }
                                Label {
                                    objectName: "routeLine"
                                    Layout.fillWidth: true
                                    wrapMode: Text.Wrap
                                    font.pixelSize: 12
                                    text: modelData.description
                                }
                                Label {
                                    objectName: "routeSummary"
                                    Layout.fillWidth: true
                                    wrapMode: Text.Wrap
                                    font.pixelSize: 12
                                    color: theme.colors.muted
                                    text: modelData.summary
                                }
                            }
                            Button {
                                objectName: "routeUp-" + index
                                flat: true
                                text: "↑"
                                enabled: index > 0 && page.online && !page.d.busy
                                onClicked: page.d.moveRoute(modelData.name, -1)
                            }
                            Button {
                                objectName: "routeDown-" + index
                                flat: true
                                text: "↓"
                                enabled: index < page.d.routes.length - 1 && page.online && !page.d.busy
                                onClicked: page.d.moveRoute(modelData.name, 1)
                            }
                            Button {
                                objectName: "routeDefault-" + index
                                flat: true
                                font.capitalization: Font.MixedCase
                                text: modelData.isDefault ? qsTr("Clear Default") : qsTr("Make Default")
                                enabled: page.online && !page.d.busy
                                onClicked: page.d.makeDefaultRoute(modelData.isDefault ? "" : modelData.name)
                            }
                            Button {
                                objectName: "routeEdit-" + index
                                flat: true
                                font.capitalization: Font.MixedCase
                                text: qsTr("Edit")
                                enabled: page.online && !page.d.busy
                                onClicked: editor.ask(modelData.name)
                            }
                            Button {
                                objectName: "routeDeleteButton-" + index
                                flat: true
                                font.capitalization: Font.MixedCase
                                text: qsTr("Delete")
                                enabled: page.online && !page.d.busy
                                onClicked: routeDelete.ask(modelData.name)
                            }
                        }
                        }
                    }
                    Label {
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        font.pixelSize: 12
                        color: theme.colors.muted
                        text: qsTr("The default route is used when a subagent task doesn’t pick one. Only route names and descriptions are shown to the agent.")
                    }
                }

                // Profile routes: the Hermes profiles subagents may run as.
                ColumnLayout {
                    objectName: "profileRoutes"
                    visible: page.d.mode === "profile_routes"
                    Layout.fillWidth: true
                    Layout.leftMargin: 16
                    Layout.rightMargin: 16
                    Layout.topMargin: 12
                    spacing: 4
                    Label { text: qsTr("Profile Routes"); font.bold: true }
                    Label {
                        objectName: "profilesEmpty"
                        visible: page.d.profiles.length === 0
                        color: theme.colors.muted
                        text: qsTr("No Hermes profiles found on this gateway.")
                    }
                    Column {
                        Layout.fillWidth: true
                        Repeater {
                        model: page.d.profiles
                        delegate: RowLayout {
                            required property var modelData
                            required property int index
                            objectName: "profileRouteRow-" + index
                            width: parent ? parent.width : 0
                            CheckBox {
                                objectName: "profileAllowed-" + index
                                checked: modelData.allowed
                                enabled: page.online && !page.d.busy
                                onToggled: {
                                    const wanted = checked
                                    checked = Qt.binding(() => modelData.allowed)
                                    page.d.allowProfile(modelData.name, wanted)
                                }
                            }
                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 0
                                Label {
                                    objectName: "profileRouteTitle"
                                    font.bold: true
                                    text: modelData.isDefault ? modelData.name + "  ·  " + qsTr("Default") : modelData.name
                                }
                                Label {
                                    objectName: "profileRouteLine"
                                    visible: modelData.allowed
                                    Layout.fillWidth: true
                                    wrapMode: Text.Wrap
                                    font.pixelSize: 12
                                    color: modelData.description.length > 0 ? theme.colors.foreground : theme.colors.muted
                                    text: modelData.description.length > 0 ? modelData.description : qsTr("No description yet")
                                }
                            }
                            Button {
                                objectName: "profileDescribeButton-" + index
                                flat: true
                                font.capitalization: Font.MixedCase
                                text: qsTr("Describe")
                                visible: modelData.allowed
                                enabled: page.online && !page.d.busy
                                onClicked: describe.ask(modelData.name, modelData.description)
                            }
                            Button {
                                objectName: "profileDefault-" + index
                                flat: true
                                font.capitalization: Font.MixedCase
                                text: modelData.isDefault ? qsTr("Clear Default") : qsTr("Make Default")
                                visible: modelData.allowed
                                enabled: page.online && !page.d.busy
                                onClicked: page.d.makeDefaultProfile(modelData.isDefault ? "" : modelData.name)
                            }
                        }
                        }
                    }
                    Label {
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        font.pixelSize: 12
                        color: theme.colors.muted
                        text: qsTr("Subagents can run as a ticked profile, with its own model, keys, skills and instructions. The default profile is used when a task doesn’t pick one.")
                    }
                }
                Item { implicitHeight: 12 }
            }
        }
    }
}
