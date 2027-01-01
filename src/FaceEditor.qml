// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// HQ 2's Edit Face (BotEditor with faceOnly, FaceChoices): the face's picture, Shuffle, a row of the eight themes,
// then the parts the theme offers (its shape, head or expression, colour, visor and shell, and the extras), each
// drawn as it would look. Save writes it to the bot on the gateway, so HQ shows it on every device; Use Default
// goes back to the face picked from its name.
Dialog {
    id: editor
    objectName: "faceEditor"
    property string profile: ""
    property string botName: ""
    property var head: ({})
    property bool saved: false
    readonly property var parts: head.theme !== undefined ? backend.faces.sections(head) : []

    function show(bot, name) {
        profile = bot
        botName = name
        const face = backend.botFace(bot)
        saved = !!face.saved
        delete face.saved
        head = face
        error.text = ""
        open()
    }
    function pick(field, value) { head = backend.faces.with(head, field, value) }

    anchors.centerIn: parent
    modal: true
    width: Math.min(parent.width - 48, 560)
    height: Math.min(parent.height - 48, 720)
    title: qsTr("Edit Face")
    padding: 16

    Connections {
        target: backend
        enabled: editor.visible
        function onBotSaved(saved) { if (saved === editor.profile) editor.close() }
        function onBotWriteFailed(title, reason) { error.text = title + ". " + reason }
    }

    contentItem: ColumnLayout {
        spacing: 10
        RowLayout {
            spacing: 12
            Image {
                objectName: "facePreview"
                source: editor.head.theme !== undefined ? backend.faces.source(editor.head) + (theme.light ? "" : "&dark=1") : ""
                sourceSize: Qt.size(96, 96)
                Layout.preferredWidth: 96
                Layout.preferredHeight: 96
            }
            ColumnLayout {
                Layout.fillWidth: true
                Label {
                    text: editor.botName
                    font.bold: true
                    font.pixelSize: 18
                    elide: Text.ElideRight
                    Layout.fillWidth: true
                }
                Button {
                    objectName: "faceShuffle"
                    text: qsTr("Shuffle face")
                    onClicked: editor.head = backend.faces.shuffle(editor.head)
                }
            }
        }
        ScrollView {
            Layout.fillWidth: true
            Layout.fillHeight: true
            contentWidth: availableWidth
            ColumnLayout {
                width: parent.width
                spacing: 8
                Repeater {
                    model: editor.parts
                    delegate: Loader {
                        id: section
                        required property var modelData
                        required property int index
                        Layout.fillWidth: true
                        sourceComponent: modelData.kind === "themes" || modelData.kind === "variants" ? pictures
                                       : modelData.kind === "colors" ? swatches
                                       : modelData.kind === "select" ? choice
                                       : modelData.kind === "toggle" ? toggle
                                       : modelData.kind === "remix" ? remix : glyph
                        Component {
                            id: pictures
                            ColumnLayout {
                                spacing: 4
                                Label {
                                    text: section.modelData.kind === "themes" ? qsTr("Themes")
                                          : section.modelData.title + "  ·  " + section.modelData.current
                                    color: theme.colors.muted
                                    font.bold: true
                                    font.pixelSize: 12
                                }
                                Flow {
                                    Layout.fillWidth: true
                                    spacing: 6
                                    Repeater {
                                        model: section.modelData.options
                                        delegate: ItemDelegate {
                                            required property var modelData
                                            required property int index
                                            objectName: "face-" + (section.modelData.field || "theme") + "-" + modelData.value
                                            width: section.modelData.kind === "themes" ? 62 : 46
                                            height: section.modelData.kind === "themes" ? 66 : 46
                                            padding: 3
                                            highlighted: modelData.selected
                                            ToolTip.visible: hovered && section.modelData.kind !== "themes"
                                            ToolTip.text: modelData.label
                                            Accessible.name: modelData.label
                                            onClicked: if (!modelData.selected) editor.pick(section.modelData.field || "theme", modelData.value)
                                            background: Rectangle {
                                                radius: theme.radius
                                                color: parent.highlighted ? theme.colors.selection : "transparent"
                                                border.color: parent.highlighted ? theme.accent : "transparent"
                                            }
                                            contentItem: ColumnLayout {
                                                spacing: 0
                                                Image {
                                                    source: modelData.source + (theme.light ? "" : "&dark=1")
                                                    sourceSize: Qt.size(36, 36)
                                                    Layout.preferredWidth: 36
                                                    Layout.preferredHeight: 36
                                                    Layout.alignment: Qt.AlignHCenter
                                                }
                                                Label {
                                                    visible: section.modelData.kind === "themes"
                                                    text: modelData.label
                                                    font.pixelSize: 11
                                                    Layout.alignment: Qt.AlignHCenter
                                                }
                                            }
                                        }
                                    }
                                }
                            }
                        }
                        Component {
                            id: swatches
                            ColumnLayout {
                                spacing: 4
                                Label {
                                    text: qsTr("Color") + "  ·  " + section.modelData.current
                                    color: theme.colors.muted
                                    font.bold: true
                                    font.pixelSize: 12
                                }
                                Flow {
                                    Layout.fillWidth: true
                                    spacing: 6
                                    Repeater {
                                        model: section.modelData.options
                                        delegate: AbstractButton {
                                            required property var modelData
                                            objectName: "face-color-" + modelData.value
                                            width: 28
                                            height: 28
                                            ToolTip.visible: hovered
                                            ToolTip.text: modelData.label
                                            Accessible.name: modelData.label
                                            onClicked: editor.pick("color", modelData.value)
                                            background: Rectangle {
                                                radius: 14
                                                color: modelData.swatch
                                                border.width: modelData.selected ? 3 : 1
                                                border.color: modelData.selected ? theme.accent : theme.colors.selection
                                            }
                                        }
                                    }
                                }
                            }
                        }
                        Component {
                            id: choice
                            RowLayout {
                                Label {
                                    Layout.fillWidth: true
                                    text: section.modelData.title
                                }
                                ComboBox {
                                    objectName: "face-" + section.modelData.field
                                    model: section.modelData.options.map(option => option.label)
                                    currentIndex: section.modelData.options.findIndex(option => option.value === section.modelData.value)
                                    onActivated: index => editor.pick(section.modelData.field, section.modelData.options[index].value)
                                }
                            }
                        }
                        Component {
                            id: toggle
                            Switch {
                                objectName: "face-" + section.modelData.field
                                text: section.modelData.title
                                checked: section.modelData.on
                                onToggled: editor.pick(section.modelData.field, checked)
                            }
                        }
                        Component {
                            id: remix
                            Button {
                                objectName: "faceRemix"
                                text: section.modelData.title
                                onClicked: editor.head = backend.faces.remix(editor.head)
                            }
                        }
                        Component {
                            id: glyph
                            ColumnLayout {
                                spacing: 2
                                Label {
                                    text: qsTr("Emoji or letters")
                                    color: theme.colors.muted
                                    font.bold: true
                                    font.pixelSize: 12
                                }
                                TextField {
                                    objectName: "faceGlyph"
                                    Layout.fillWidth: true
                                    maximumLength: 64
                                    text: section.modelData.value
                                    onTextEdited: if (text.trim().length > 0) editor.pick("glyph", text)
                                }
                                Label {
                                    text: qsTr("Use one emoji or up to two letters.")
                                    color: theme.colors.muted
                                    font.pixelSize: 12
                                }
                            }
                        }
                    }
                }
            }
        }
        Label {
            id: error
            objectName: "faceError"
            visible: text.length > 0
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            color: theme.colors.red
        }
        RowLayout {
            Button {
                objectName: "faceUseDefault"
                text: qsTr("Use Default")
                enabled: editor.saved && !backend.botWriting
                onClicked: backend.saveFace(editor.profile, {}, true)
            }
            Item { Layout.fillWidth: true }
            Button {
                text: qsTr("Cancel")
                onClicked: editor.close()
            }
            Button {
                objectName: "faceSave"
                text: qsTr("Save")
                highlighted: true
                enabled: !backend.botWriting && backend.status === "connected"
                onClicked: backend.saveFace(editor.profile, editor.head, false)
            }
        }
    }
}
