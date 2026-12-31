// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// The chat's model for its next reply, with Reasoning and Fast (HQ's spec 1x-menus, §4.6 to §6): starred
// models first, then each provider's, searchable by every word typed. A pick switches and closes.
Popup {
    id: panel
    objectName: "modelPanel"
    modal: true
    focus: true
    padding: 16
    width: Math.min(parent.width - 48, 520)
    height: Math.min(parent.height - 48, 620)
    anchors.centerIn: parent
    background: Rectangle {
        color: theme.background
        border.color: theme.colors.selection
        radius: theme.radius
    }
    signal openPrices()
    signal openUsage()
    signal openPrompts()

    readonly property string priceFact: {
        backend.models
        backend.model
        backend.modelProvider
        backend.modelPricesRevision
        return backend.modelPriceSubtitle()
    }
    readonly property string planFact: {
        backend.models
        backend.model
        backend.modelProvider
        backend.usageRevision
        return backend.usageSubtitle()
    }

    onOpened: {
        backend.loadModels(false)
        search.text = ""
        search.forceActiveFocus()
    }

    function effortName(level) {
        switch (level) {
        case "none": return qsTr("Off")
        case "minimal": return qsTr("Minimal")
        case "low": return qsTr("Low")
        case "medium": return qsTr("Medium")
        case "high": return qsTr("High")
        case "xhigh": return qsTr("Extra high")
        case "max": return qsTr("Max")
        case "ultra": return qsTr("Ultra")
        default: return level
        }
    }

    readonly property var capabilities: { backend.models; return backend.modelCapabilities(backend.model, backend.modelProvider) }
    // Rows for the list: {section, id, name, provider, providerName, favorite}.
    readonly property var rows: {
        const words = search.text.toLowerCase().split(/\s+/).filter(w => w.length > 0)
        const matches = (row) => {
            const hay = (row.id + " " + row.name + " " + row.provider + " " + row.providerName).toLowerCase()
            return words.every(w => hay.indexOf(w) >= 0)
        }
        const all = []
        const byKey = {}
        for (const provider of backend.models) {
            for (const model of provider.models) {
                const row = { id: model.id, name: model.name, provider: provider.slug, providerName: provider.name }
                byKey[provider.slug + "::" + model.id] = row
                all.push(row)
            }
        }
        const out = []
        // Starred first, while not searching, and still in their provider's place below.
        if (words.length === 0) {
            for (const key of backend.favoriteModels) {
                const row = byKey[key]
                if (row)
                    out.push(Object.assign({ section: qsTr("Favorites"), favorite: true, starred: true }, row))
            }
        }
        for (const row of all) {
            if (matches(row))
                out.push(Object.assign({ section: row.providerName, favorite: false,
                                         starred: backend.favoriteModels.indexOf(row.provider + "::" + row.id) >= 0 }, row))
        }
        return out
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 8

        RowLayout {
            Layout.fillWidth: true
            Label {
                Layout.fillWidth: true
                text: qsTr("Models")
                font.bold: true
                font.pixelSize: 18
            }
            Button {
                objectName: "modelsRefresh"
                flat: true
                focusPolicy: Qt.NoFocus
                font.capitalization: Font.MixedCase
                text: qsTr("Refresh")
                enabled: !backend.modelsLoading && backend.ready
                onClicked: backend.loadModels(true)
            }
        }
        TextField {
            id: search
            objectName: "modelSearch"
            Layout.fillWidth: true
            placeholderText: qsTr("Search models")
            Keys.onReturnPressed: if (list.count > 0) list.itemAtIndex(0).pick()
        }
        Label {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            color: theme.colors.muted
            text: backend.ready ? qsTr("Applies to this chat only.")
                                : qsTr("You're offline. Models can be changed when you reconnect.")
        }
        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            Button {
                objectName: "modelPriceButton"
                Layout.fillWidth: true
                flat: true
                enabled: backend.ready
                font.capitalization: Font.MixedCase
                text: qsTr("Price") + ": " + (panel.priceFact.length > 0 ? panel.priceFact : "—") + "  ›"
                onClicked: {
                    panel.close()
                    panel.openPrices()
                }
            }
            Button {
                objectName: "modelPlanButton"
                Layout.fillWidth: true
                flat: true
                enabled: backend.ready
                font.capitalization: Font.MixedCase
                text: qsTr("Plan") + ": " + (panel.planFact.length > 0 ? panel.planFact : "—") + "  ›"
                onClicked: {
                    panel.close()
                    panel.openUsage()
                }
            }
            // HQ's Prompts row under Model: the library, with how many are saved.
            Button {
                objectName: "modelPromptsButton"
                Layout.fillWidth: true
                flat: true
                font.capitalization: Font.MixedCase
                text: qsTr("Prompts") + (backend.promptLibrary.count > 0 ? ": " + qsTr("%n saved", "", backend.promptLibrary.count) : "") + "  ›"
                onClicked: {
                    panel.close()
                    panel.openPrompts()
                }
            }
        }

        Label {
            objectName: "modelsState"
            Layout.fillWidth: true
            visible: list.count === 0
            wrapMode: Text.Wrap
            color: theme.colors.muted
            text: backend.modelsLoading ? qsTr("Loading models…")
                : backend.modelsError.length > 0 ? qsTr("Couldn't load models. %1").arg(backend.modelsError)
                : search.text.trim().length > 0 ? qsTr("No results for “%1”").arg(search.text.trim())
                : qsTr("No models available")
        }
        Button {
            visible: backend.modelsError.length > 0 && !backend.modelsLoading
            flat: true
            font.capitalization: Font.MixedCase
            text: qsTr("Try again")
            onClicked: backend.loadModels(true)
        }

        ListView {
            id: list
            objectName: "modelList"
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            model: panel.rows
            section.property: "section"
            section.delegate: Label {
                required property string section
                width: ListView.view.width
                topPadding: 8
                bottomPadding: 2
                text: section
                color: theme.colors.muted
                font.bold: true
            }
            delegate: ItemDelegate {
                id: row
                required property var modelData
                readonly property bool current: modelData.id === backend.model && modelData.provider === backend.modelProvider
                objectName: "model-" + modelData.provider + "-" + modelData.id
                width: ListView.view.width
                enabled: backend.ready
                function pick() {
                    panel.close()
                    if (!row.current)
                        backend.switchModel(modelData.id, modelData.provider)
                }
                onClicked: pick()
                contentItem: RowLayout {
                    spacing: 8
                    Label {
                        text: row.current ? "✓" : ""
                        color: theme.accent
                        Layout.preferredWidth: 14
                    }
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 0
                        Label { text: row.modelData.name; Layout.fillWidth: true; elide: Text.ElideRight }
                        Label {
                            visible: row.modelData.favorite
                            text: row.modelData.providerName
                            color: theme.colors.muted
                            font.pixelSize: Math.round(win.font.pixelSize * 0.85)
                        }
                    }
                    // Stars stay on this computer and work offline: they only order the list.
                    Button {
                        objectName: "star-" + row.modelData.provider + "-" + row.modelData.id
                        flat: true
                        focusPolicy: Qt.NoFocus
                        enabled: true
                        text: row.modelData.starred ? "★" : "☆"
                        Accessible.name: qsTr("Favorite %1").arg(row.modelData.name)
                        onClicked: backend.toggleFavoriteModel(row.modelData.id, row.modelData.provider)
                    }
                }
            }
        }

        RowLayout {
            Layout.fillWidth: true
            visible: backend.model.length > 0
            spacing: 12
            Label {
                visible: panel.capabilities.reasoning !== false
                text: qsTr("Reasoning")
            }
            ComboBox {
                id: reasoning
                objectName: "reasoningChoice"
                visible: panel.capabilities.reasoning !== false
                enabled: backend.ready
                readonly property var levels: (panel.capabilities.canDisableReasoning === false ? [] : ["none"])
                                              .concat(["minimal", "low", "medium", "high", "xhigh", "max", "ultra"])
                model: levels.map(l => panel.effortName(l))
                currentIndex: Math.max(0, levels.indexOf(backend.reasoningEffort.length > 0 ? backend.reasoningEffort : "medium"))
                onActivated: (index) => backend.setReasoning(levels[index])
            }
            Item { Layout.fillWidth: true }
            Switch {
                objectName: "fastSwitch"
                // Offered where the model can go faster, or to turn it off where it's on.
                visible: panel.capabilities.fast === true || backend.fast
                enabled: backend.ready
                text: qsTr("Fast")
                checked: backend.fast
                onToggled: backend.setFast(checked)
            }
        }
    }
}
