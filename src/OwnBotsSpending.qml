// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Spending for Bots on this computer (docs/own-bots.md, step 4c), as HQ 2's Token Usage has it: what the Bot on show
// spent today and this month, its daily and monthly limits and those for all Bots, and each model's price per million
// tokens. Under a limit, a model needs a price, and a request nobody could count stops the next until you go on.
ColumnLayout {
    id: spending
    objectName: "ownBotsSpending"
    required property var own
    readonly property var report: own.spending || ({})
    spacing: 6

    Label {
        text: qsTr("Spending")
        color: theme.colors.muted
        font.pixelSize: 12
        font.bold: true
    }
    Label {
        objectName: "ownBotsSpendingLine"
        Layout.fillWidth: true
        wrapMode: Text.Wrap
        text: spending.report.line || ""
    }
    Label {
        Layout.fillWidth: true
        visible: text.length > 0
        wrapMode: Text.Wrap
        color: theme.colors.muted
        text: spending.report.sharedLine || ""
    }
    RowLayout {
        objectName: "ownBotsSpendingReview"
        Layout.fillWidth: true
        visible: spending.report.review === true
        Label {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            color: theme.colors.red
            text: qsTr("A provider didn't say what a request cost, so the Bot waits. Look at the provider's own bill, then go on.")
        }
        Button {
            objectName: "ownBotsSpendingGoOn"
            flat: true
            font.capitalization: Font.MixedCase
            text: qsTr("Go On")
            onClicked: spending.own.reviewSpending(!(spending.report.scope && spending.report.scope.review))
        }
    }
    GridLayout {
        Layout.fillWidth: true
        columns: 3
        columnSpacing: 6
        Label { text: qsTr("Limit for this Bot") }
        TextField {
            id: daily
            objectName: "ownBotsDailyLimit"
            Layout.fillWidth: true
            placeholderText: qsTr("$ a day")
            text: spending.report.daily || ""
            selectByMouse: true
        }
        TextField {
            id: monthly
            objectName: "ownBotsMonthlyLimit"
            Layout.fillWidth: true
            placeholderText: qsTr("$ a month")
            text: spending.report.monthly || ""
            selectByMouse: true
        }
        Label { text: qsTr("Limit for all Bots") }
        TextField {
            id: sharedDaily
            objectName: "ownBotsSharedDailyLimit"
            Layout.fillWidth: true
            placeholderText: qsTr("$ a day")
            text: spending.report.shared && spending.report.shared.daily !== null ? String(spending.report.shared.daily) : ""
            selectByMouse: true
        }
        TextField {
            id: sharedMonthly
            objectName: "ownBotsSharedMonthlyLimit"
            Layout.fillWidth: true
            placeholderText: qsTr("$ a month")
            text: spending.report.shared && spending.report.shared.monthly !== null ? String(spending.report.shared.monthly) : ""
            selectByMouse: true
        }
    }
    Button {
        objectName: "ownBotsLimitsSave"
        Layout.alignment: Qt.AlignRight
        flat: true
        font.capitalization: Font.MixedCase
        text: qsTr("Save Limits")
        onClicked: {
            spending.own.saveLimits(false, daily.text, monthly.text)
            spending.own.saveLimits(true, sharedDaily.text, sharedMonthly.text)
        }
    }
    Label {
        Layout.fillWidth: true
        wrapMode: Text.Wrap
        color: theme.colors.muted
        font.pixelSize: 12
        text: qsTr("Prices in dollars per million tokens: in, out, and cached (empty: as in). Under a limit, a model needs one.")
    }
    Repeater {
        objectName: "ownBotsPrices"
        model: spending.report.models || []
        delegate: ColumnLayout {
            id: row
            required property var modelData
            required property int index
            Layout.fillWidth: true
            spacing: 2
            Label {
                Layout.fillWidth: true
                elide: Text.ElideRight
                font.family: "monospace"
                text: row.modelData.model + "  ·  " + row.modelData.used
            }
            RowLayout {
                Layout.fillWidth: true
                TextField {
                    id: priceIn
                    objectName: "ownBotsPriceIn-" + row.index
                    Layout.fillWidth: true
                    placeholderText: qsTr("In")
                    text: row.modelData.input
                    selectByMouse: true
                }
                TextField {
                    id: priceOut
                    objectName: "ownBotsPriceOut-" + row.index
                    Layout.fillWidth: true
                    placeholderText: qsTr("Out")
                    text: row.modelData.output
                    selectByMouse: true
                }
                TextField {
                    id: priceCached
                    objectName: "ownBotsPriceCached-" + row.index
                    Layout.fillWidth: true
                    placeholderText: qsTr("Cached")
                    text: row.modelData.cached
                    selectByMouse: true
                }
                Button {
                    objectName: "ownBotsPriceSave-" + row.index
                    flat: true
                    font.capitalization: Font.MixedCase
                    text: qsTr("Save")
                    onClicked: spending.own.savePrice(row.modelData.model, priceIn.text, priceOut.text, priceCached.text)
                }
            }
        }
    }
}
