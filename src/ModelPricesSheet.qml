// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Model Prices (HQ's spec 1x-menus, ModelPricesSheet.swift): every model of the signed-in providers with what it
// costs per million tokens, the chat's provider first and its model checked; subscriptions say "Included". Prices are
// the gateway's, else models.dev's list prices. Search narrows by every word typed.
Popup {
    id: sheet
    objectName: "modelPricesSheet"
    modal: true
    focus: true
    padding: 16
    width: Math.min(parent.width - 48, 620)
    height: Math.min(parent.height - 48, 720)
    anchors.centerIn: parent
    background: Rectangle {
        color: theme.background
        border.color: theme.colors.selection
        radius: theme.radius
    }

    readonly property var sections: {
        backend.models
        backend.model
        backend.modelProvider
        backend.modelPricesRevision
        return backend.modelPriceSections(search.text)
    }

    onOpened: {
        search.text = ""
        backend.refreshModelPrices()
        search.forceActiveFocus()
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 8

        RowLayout {
            Layout.fillWidth: true
            Label {
                Layout.fillWidth: true
                text: qsTr("Model Prices")
                font.bold: true
                font.pixelSize: 18
            }
            Button {
                objectName: "modelPricesDone"
                flat: true
                font.capitalization: Font.MixedCase
                text: qsTr("Done")
                onClicked: sheet.close()
            }
        }
        TextField {
            id: search
            objectName: "modelPricesSearch"
            Layout.fillWidth: true
            placeholderText: qsTr("Search Models")
        }
        Label {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            color: theme.colors.muted
            visible: backend.modelPricesFallbackFailed && !backend.modelPricesFallbackBusy
            text: qsTr("List prices couldn’t be reached.")
        }
        Button {
            objectName: "modelPricesRetryFallback"
            visible: backend.modelPricesFallbackFailed && !backend.modelPricesFallbackBusy
            flat: true
            font.capitalization: Font.MixedCase
            text: qsTr("Try Again")
            onClicked: backend.retryModelPricesFallback()
        }
        RowLayout {
            visible: backend.modelPricesFallbackBusy
            spacing: 8
            BusyIndicator { running: parent.visible; implicitWidth: 16; implicitHeight: 16 }
            Label { text: qsTr("Looking up list prices…"); color: theme.colors.muted }
        }
        Label {
            objectName: "modelPricesState"
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            color: theme.colors.muted
            visible: sheet.sections.length === 0
            text: backend.modelsLoading ? qsTr("Loading models…")
                : backend.modelsError.length > 0 ? qsTr("Couldn’t load the models.") + " " + backend.modelsError
                : search.text.trim().length > 0 ? qsTr("No results for “%1”").arg(search.text.trim())
                : qsTr("No signed-in provider lists models.")
        }
        Button {
            objectName: "modelPricesRetry"
            visible: sheet.sections.length === 0 && backend.modelsError.length > 0 && !backend.modelsLoading
            flat: true
            font.capitalization: Font.MixedCase
            text: qsTr("Try Again")
            onClicked: backend.refreshModelPrices()
        }

        ScrollView {
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            contentWidth: availableWidth
            ColumnLayout {
                width: parent.width
                spacing: 4
                Repeater {
                    model: sheet.sections
                    delegate: ColumnLayout {
                        id: section
                        required property var modelData
                        objectName: "priceSection-" + modelData.id
                        Layout.fillWidth: true
                        spacing: 2
                        Label {
                            Layout.leftMargin: 4
                            Layout.topMargin: 8
                            text: section.modelData.title
                            color: theme.colors.muted
                            font.bold: true
                        }
                        Repeater {
                            model: section.modelData.rows
                            delegate: ItemDelegate {
                                id: priceRow
                                required property var modelData
                                objectName: "priceRow-" + modelData.id
                                Layout.fillWidth: true
                                width: parent.width
                                contentItem: RowLayout {
                                    spacing: 8
                                    ColumnLayout {
                                        Layout.fillWidth: true
                                        spacing: 2
                                        Label {
                                            Layout.fillWidth: true
                                            text: priceRow.modelData.name
                                            elide: Text.ElideRight
                                        }
                                        Label {
                                            Layout.fillWidth: true
                                            text: priceRow.modelData.detail
                                            color: theme.colors.muted
                                            font.pixelSize: Math.round(win.font.pixelSize * 0.85)
                                        }
                                    }
                                    Label {
                                        visible: priceRow.modelData.current
                                        text: "✓ " + qsTr("This Chat")
                                        color: theme.accent
                                        font.pixelSize: Math.round(win.font.pixelSize * 0.85)
                                    }
                                }
                                // Right-click copies the model id, as the sheet's row menu does.
                                TapHandler {
                                    acceptedButtons: Qt.RightButton
                                    onTapped: backend.copyText(priceRow.modelData.model)
                                }
                                ToolTip.visible: hover.hovered
                                ToolTip.text: qsTr("Right-click to copy the model ID")
                                HoverHandler { id: hover }
                            }
                        }
                        Label {
                            visible: section.modelData.footer.length > 0
                            Layout.leftMargin: 4
                            Layout.bottomMargin: 6
                            Layout.fillWidth: true
                            wrapMode: Text.Wrap
                            text: section.modelData.footer
                            color: theme.colors.muted
                            font.pixelSize: Math.round(win.font.pixelSize * 0.85)
                        }
                    }
                }
            }
        }
    }
}
