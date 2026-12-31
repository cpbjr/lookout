// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Ctrl+K (HQ's More search, spec 3x-morepages §18): chats, pages, bots, settings and actions in one search. Arrows
// choose, Enter opens, Esc closes. "Search what was said" hands the words to the chats list's own search.
Popup {
    id: palette
    objectName: "commandPalette"
    readonly property var page: backend.palette
    property int current: 0
    // What the window does with a pick; the window knows the sidebar and the gateway menu.
    signal searchSaid(string text)
    signal switchGateway()
    signal openPrompts()

    parent: Overlay.overlay
    x: Math.round((parent.width - width) / 2)
    y: Math.round(parent.height * 0.12)
    width: Math.min(620, parent.width - 48)
    height: Math.min(content.implicitHeight + 24, parent.height * 0.76)
    padding: 12
    modal: true
    focus: true
    background: Rectangle { color: theme.background; border.color: theme.colors.selection; radius: theme.radius }

    onOpened: {
        field.text = ""
        page.setQuery("")
        current = 0
        field.forceActiveFocus()
    }

    // Rows to choose from: each result, then "Search what was said" when something is typed.
    readonly property int rowCount: page.count + (field.text.trim().length > 0 ? 1 : 0)

    function activate(index) {
        if (index < 0 || index >= rowCount)
            return
        if (index >= page.count) {
            const words = field.text.trim()
            close()
            searchSaid(words)
            return
        }
        const r = page.results[index]
        close()
        if (r.kind === "page") {
            if (r.id === "jobs") backend.jobs.show()
            else if (r.id === "briefs") backend.briefs.show()
            else if (r.id === "gbrain") backend.gbrain.show(backend.botProfile)
            else if (r.id === "kanban") backend.kanban.show()
            else if (r.id === "tasks") backend.tasks.show()
            else if (r.id === "tiles") backend.tiles.show()
            else if (r.id === "artifacts") backend.artifacts.show()
            else if (r.id === "capabilities") backend.capabilities.show(backend.botProfile)
            else if (r.id === "settings") { backend.settings.show(); backend.settings.back() }
        } else if (r.kind === "settings") {
            if (r.id.length === 0 || r.id === "about") { backend.settings.show(); backend.settings.back() }
            else backend.settings.open(r.id)
        } else if (r.kind === "bot") {
            backend.openBot(r.profile)
        } else if (r.kind === "session") {
            backend.openChat(r.profile, r.id)
        } else if (r.kind === "action") {
            if (r.id === "new-chat") backend.newChat()
            else if (r.id === "new-bot") backend.settings.askNewBot()
            else if (r.id === "new-task") backend.kanban.askNewTask()
            else if (r.id === "switch-gateway") switchGateway()
            else if (r.id === "prompts") openPrompts()
            else if (r.id === "update-hermes") { backend.settings.open("status"); backend.openUpdate() }
        }
    }

    contentItem: ColumnLayout {
        id: content
        spacing: 8
        TextField {
            id: field
            objectName: "paletteField"
            Layout.fillWidth: true
            placeholderText: qsTr("Search chats, pages, bots and actions")
            selectByMouse: true
            onTextChanged: {
                palette.page.setQuery(text)
                palette.current = 0
            }
            Keys.onDownPressed: palette.current = Math.min(palette.current + 1, palette.rowCount - 1)
            Keys.onUpPressed: palette.current = Math.max(palette.current - 1, 0)
            Keys.onEscapePressed: palette.close()
            onAccepted: palette.activate(palette.current)
        }
        Label {
            objectName: "paletteHint"
            visible: field.text.trim().length === 0
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            color: theme.colors.muted
            text: qsTr("Type to find a chat, a bot, a page such as Usage, or an action such as New Chat.")
        }
        Label {
            objectName: "paletteEmpty"
            visible: field.text.trim().length > 0 && palette.page.count === 0
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            color: theme.colors.muted
            text: qsTr("No Results for “%1”").arg(field.text.trim())
        }
        ScrollView {
            id: scroller
            visible: palette.rowCount > 0
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.preferredHeight: rows.implicitHeight
            contentWidth: availableWidth
            clip: true
            ColumnLayout {
                id: rows
                width: scroller.availableWidth
                spacing: 0
                Repeater {
                    model: palette.page.results
                    delegate: ColumnLayout {
                        required property var modelData
                        required property int index
                        Layout.fillWidth: true
                        spacing: 0
                        Label {
                            visible: modelData.first
                            Layout.topMargin: index === 0 ? 0 : 8
                            Layout.leftMargin: 8
                            color: theme.colors.muted
                            font.pixelSize: 12
                            font.bold: true
                            text: modelData.groupTitle
                        }
                        ItemDelegate {
                            objectName: "paletteRow-" + index
                            Layout.fillWidth: true
                            highlighted: palette.current === index
                            topPadding: 6
                            bottomPadding: 6
                            onHoveredChanged: if (hovered) palette.current = index
                            onClicked: palette.activate(index)
                            contentItem: RowLayout {
                                spacing: 10
                                Label { text: modelData.glyph; Layout.preferredWidth: 22; horizontalAlignment: Text.AlignHCenter }
                                Label { text: modelData.title; Layout.fillWidth: true; elide: Text.ElideRight }
                                Label { text: modelData.detail; color: theme.colors.muted; elide: Text.ElideRight; Layout.maximumWidth: 240 }
                            }
                        }
                    }
                }
                ItemDelegate {
                    objectName: "paletteSearchSaid"
                    visible: field.text.trim().length > 0
                    Layout.fillWidth: true
                    Layout.topMargin: 8
                    highlighted: palette.current === palette.page.count
                    topPadding: 6
                    bottomPadding: 6
                    onHoveredChanged: if (hovered) palette.current = palette.page.count
                    onClicked: palette.activate(palette.page.count)
                    contentItem: RowLayout {
                        spacing: 10
                        Label { text: "🔎"; Layout.preferredWidth: 22; horizontalAlignment: Text.AlignHCenter }
                        Label {
                            Layout.fillWidth: true
                            elide: Text.ElideRight
                            text: palette.page.moreSessions > 0
                                  ? qsTr("Search what was said for “%1” (%n more chats)", "", palette.page.moreSessions).arg(field.text.trim())
                                  : qsTr("Search what was said for “%1”").arg(field.text.trim())
                        }
                    }
                }
            }
        }
    }
}
