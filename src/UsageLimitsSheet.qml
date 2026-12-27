// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// ⋯ › Usage & Limits (HQ's spec 1x-menus §2.1, §4.8; UsageLimitsSheet.swift): what is left on each signed-in plan (a
// bar per allowance, when it fills again, pace, a rate limit), each pay-as-you-go login's balance where Hermes reports
// one (/usage, billing.state), the plan credits Hermes reports, this chat's tokens and cost, and the live /usage report.
Popup {
    id: sheet
    objectName: "usageLimitsSheet"
    modal: true
    focus: true
    padding: 16
    width: Math.min(parent.width - 48, 680)
    height: Math.min(parent.height - 48, 760)
    anchors.centerIn: parent
    background: Rectangle {
        color: theme.background
        border.color: theme.colors.selection
        radius: theme.radius
    }

    property double nowMs: Date.now()
    property int tick: 0
    property bool quietOpen: false

    readonly property var blocks: {
        backend.models
        backend.model
        backend.modelProvider
        backend.usageRevision
        sheet.tick
        return backend.usageBlocks(sheet.nowMs)
    }
    readonly property var headline: {
        backend.models
        backend.model
        backend.modelProvider
        backend.usageRevision
        sheet.tick
        return backend.usageHeadline(sheet.nowMs)
    }
    readonly property var balances: {
        backend.models
        backend.model
        backend.modelProvider
        backend.usageRevision
        sheet.tick
        return backend.usageBalanceRows(sheet.nowMs)
    }
    readonly property var shownBalances: balances.filter(b => !b.quiet)
    readonly property var quietBalances: balances.filter(b => b.quiet)
    readonly property bool balancesFirst: shownBalances.length > 0 && shownBalances[0].current
    readonly property var chatRows: {
        backend.usageRevision
        backend.modelPricesRevision
        sheet.tick
        return backend.usageChatRows(sheet.nowMs)
    }
    readonly property var credits: {
        backend.usageRevision
        return backend.usageCredits()
    }
    readonly property string freshness: {
        backend.usageRevision
        backend.status
        sheet.tick
        return backend.usageFreshness(sheet.nowMs)
    }
    readonly property bool loading: backend.modelsLoading && blocks.length === 0
    readonly property bool failed: backend.modelsError.length > 0 && blocks.length === 0

    onOpened: {
        sheet.nowMs = Date.now()
        sheet.quietOpen = false
        reportPopup.close()
        backend.openUsageLimits()
        forceActiveFocus()
    }

    Timer {
        interval: 30000
        repeat: true
        running: sheet.opened
        onTriggered: {
            sheet.nowMs = Date.now()
            sheet.tick++
        }
    }

    component SectionTitle: Label {
        Layout.leftMargin: 2
        Layout.topMargin: 10
        color: theme.colors.muted
        font.pixelSize: 12
        font.bold: true
    }

    component GaugeRow: ColumnLayout {
        id: gaugeRow
        property var gauge: ({ title: "", leftText: "", left: 0, low: false, warning: false, elapsed: -1, reset: "", paceText: "" })
        Layout.fillWidth: true
        spacing: 3
        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            Label {
                Layout.fillWidth: true
                text: gaugeRow.gauge.title
                wrapMode: Text.Wrap
            }
            Label {
                text: gaugeRow.gauge.leftText
                color: gaugeRow.gauge.low ? theme.colors.red
                     : gaugeRow.gauge.warning ? theme.colors.orange : theme.foreground
                font.bold: gaugeRow.gauge.warning
            }
        }
        Item {
            Layout.fillWidth: true
            Layout.preferredHeight: 8
            Rectangle {
                anchors.fill: parent
                radius: 4
                color: theme.colors.selection
            }
            Rectangle {
                height: parent.height
                width: Math.max(gaugeRow.gauge.left > 0 ? 2 : 0, parent.width * gaugeRow.gauge.left)
                radius: 4
                color: gaugeRow.gauge.low ? theme.colors.red
                     : gaugeRow.gauge.warning ? theme.colors.orange : theme.accent
            }
            Rectangle {
                visible: gaugeRow.gauge.elapsed >= 0
                x: parent.width * gaugeRow.gauge.elapsed
                y: -1
                width: 1
                height: parent.height + 2
                color: theme.foreground
                opacity: 0.55
            }
        }
        Label {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            text: [gaugeRow.gauge.reset, gaugeRow.gauge.paceText].filter(s => s.length > 0).join(" · ")
            color: theme.colors.muted
            font.pixelSize: Math.round(win.font.pixelSize * 0.85)
            visible: text.length > 0
        }
    }

    component BalanceRowView: RowLayout {
        id: balanceRow
        property var rowData
        Layout.fillWidth: true
        spacing: 8
        ColumnLayout {
            Layout.fillWidth: true
            spacing: 1
            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: balanceRow.rowData.label
                color: theme.foreground
            }
            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                visible: text.length > 0
                text: balanceRow.rowData.note || ""
                color: theme.colors.muted
                font.pixelSize: Math.round(win.font.pixelSize * 0.85)
            }
        }
        Label {
            Layout.maximumWidth: 240
            wrapMode: Text.Wrap
            horizontalAlignment: Text.AlignRight
            text: balanceRow.rowData.value
            color: (balanceRow.rowData.balanceKind === "amount" || balanceRow.rowData.balanceKind === "unlimited")
                   ? theme.foreground : theme.colors.muted
        }
    }

    component BalanceSection: ColumnLayout {
        id: balanceSection
        property var shown: []
        property var quiet: []
        Layout.fillWidth: true
        spacing: 4
        SectionTitle { text: qsTr("Pay As You Go") }
        Repeater {
            model: balanceSection.shown
            delegate: BalanceRowView {
                required property var modelData
                Layout.fillWidth: true
                rowData: modelData
                objectName: "usageBalance-" + modelData.provider
            }
        }
        Button {
            objectName: "usageQuietBalances"
            visible: balanceSection.quiet.length > 0
            flat: true
            Layout.fillWidth: true
            font.capitalization: Font.MixedCase
            text: (sheet.quietOpen ? "▾  " : "▸  ") + qsTr("Balance not reported")
                  + (sheet.quietOpen ? "" : " — " + balanceSection.quiet.map(r => r.title).join(", "))
            onClicked: sheet.quietOpen = !sheet.quietOpen
        }
        Repeater {
            model: sheet.quietOpen ? balanceSection.quiet : []
            delegate: BalanceRowView {
                required property var modelData
                Layout.fillWidth: true
                rowData: modelData
                opacity: 0.85
                objectName: "usageBalance-" + modelData.provider
            }
        }
        Button {
            objectName: "usageBalancesRetry"
            visible: sheet.balances.some(b => b.balanceKind === "failed")
            flat: true
            font.capitalization: Font.MixedCase
            text: qsTr("Check Again")
            onClicked: backend.retryUsageBalances()
        }
        Label {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            text: qsTr("Balances as Hermes reports them. A provider paid by API key may not report one.")
            color: theme.colors.muted
            font.pixelSize: Math.round(win.font.pixelSize * 0.85)
        }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 6

        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 1
                Label {
                    text: qsTr("Usage & Limits")
                    font.bold: true
                    font.pixelSize: 18
                }
                Label {
                    objectName: "usageFreshness"
                    visible: text.length > 0
                    text: sheet.freshness
                    color: theme.colors.muted
                    font.pixelSize: Math.round(win.font.pixelSize * 0.85)
                }
            }
            Button {
                objectName: "usageRefresh"
                flat: true
                enabled: backend.ready
                font.capitalization: Font.MixedCase
                text: qsTr("Refresh")
                onClicked: backend.openUsageLimits()
            }
            Button {
                objectName: "usageDone"
                flat: true
                font.capitalization: Font.MixedCase
                text: qsTr("Done")
                onClicked: sheet.close()
            }
        }

        RowLayout {
            visible: sheet.loading
            spacing: 8
            BusyIndicator { running: sheet.loading; implicitWidth: 16; implicitHeight: 16 }
            Label { text: qsTr("Checking your plans…"); color: theme.colors.muted }
        }
        ColumnLayout {
            visible: sheet.failed
            spacing: 4
            Label {
                objectName: "usageError"
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: qsTr("Couldn’t read your plans.") + " " + backend.modelsError
            }
            Button {
                objectName: "usageRetry"
                flat: true
                font.capitalization: Font.MixedCase
                text: qsTr("Try Again")
                onClicked: backend.openUsageLimits()
            }
        }
        Label {
            objectName: "usageNone"
            visible: !sheet.loading && !sheet.failed && sheet.blocks.length === 0
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            text: qsTr("None of your signed-in providers report a plan limit.")
            color: theme.colors.muted
        }

        ScrollView {
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            contentWidth: availableWidth
            ColumnLayout {
                width: parent.width
                spacing: 6

                // The chat's provider's tightest allowance leads in a card.
                ColumnLayout {
                    objectName: "usageHeadline"
                    visible: !!(sheet.headline && sheet.headline.block)
                    Layout.fillWidth: true
                    spacing: 4
                    SectionTitle { text: qsTr("At a Glance") }
                    Rectangle {
                        Layout.fillWidth: true
                        implicitHeight: headlineColumn.implicitHeight + 24
                        radius: theme.radius
                        color: theme.colors.selection
                        border.color: sheet.headline.gauge && sheet.headline.gauge.warning ? theme.colors.orange : "transparent"
                        ColumnLayout {
                            id: headlineColumn
                            anchors.fill: parent
                            anchors.margins: 12
                            spacing: 6
                            RowLayout {
                                Layout.fillWidth: true
                                Label {
                                    Layout.fillWidth: true
                                    text: sheet.headline.block
                                          ? [sheet.headline.block.title, sheet.headline.block.account].filter(s => s && s.length > 0).join(" · ")
                                          : ""
                                    font.bold: true
                                    wrapMode: Text.Wrap
                                }
                                Label {
                                    visible: !!(sheet.headline && sheet.headline.block && sheet.headline.block.current)
                                    text: qsTr("This Chat")
                                    color: theme.accent
                                    font.pixelSize: Math.round(win.font.pixelSize * 0.85)
                                }
                            }
                            RowLayout {
                                Layout.fillWidth: true
                                Label {
                                    text: sheet.headline.gauge ? sheet.headline.gauge.title : ""
                                    color: theme.colors.muted
                                    Layout.fillWidth: true
                                }
                                Label {
                                    objectName: "usageHeadlinePercent"
                                    text: sheet.headline.gauge ? sheet.headline.gauge.leftText : ""
                                    font.pixelSize: 22
                                    font.bold: true
                                    color: sheet.headline.gauge && sheet.headline.gauge.low ? theme.colors.red
                                         : sheet.headline.gauge && sheet.headline.gauge.warning ? theme.colors.orange : theme.foreground
                                }
                            }
                            Item {
                                Layout.fillWidth: true
                                Layout.preferredHeight: 8
                                visible: sheet.headline.gauge !== undefined
                                Rectangle { anchors.fill: parent; radius: 4; color: theme.background; opacity: 0.6 }
                                Rectangle {
                                    height: parent.height
                                    width: Math.max(2, parent.width * (sheet.headline.gauge ? sheet.headline.gauge.left : 0))
                                    radius: 4
                                    color: sheet.headline.gauge && sheet.headline.gauge.low ? theme.colors.red
                                         : sheet.headline.gauge && sheet.headline.gauge.warning ? theme.colors.orange : theme.accent
                                }
                            }
                            Label {
                                Layout.fillWidth: true
                                wrapMode: Text.Wrap
                                text: sheet.headline.gauge
                                      ? [sheet.headline.gauge.reset, sheet.headline.gauge.paceText].filter(s => s && s.length > 0).join(" · ")
                                      : ""
                                color: theme.colors.muted
                                font.pixelSize: Math.round(win.font.pixelSize * 0.85)
                                visible: text.length > 0
                            }
                        }
                    }
                }

                BalanceSection {
                    visible: sheet.balancesFirst
                    shown: sheet.shownBalances
                    quiet: sheet.quietBalances
                }

                Repeater {
                    model: sheet.blocks
                    delegate: ColumnLayout {
                        id: blockSection
                        required property var modelData
                        objectName: "usageBlock-" + modelData.id
                        Layout.fillWidth: true
                        spacing: 5
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 8
                            Label {
                                Layout.fillWidth: true
                                wrapMode: Text.Wrap
                                text: [blockSection.modelData.title, blockSection.modelData.account]
                                      .filter(s => s && s.length > 0).join(" · ")
                                color: theme.colors.muted
                                font.pixelSize: 12
                                font.bold: true
                            }
                            Label {
                                visible: blockSection.modelData.current
                                text: qsTr("This Chat")
                                color: theme.accent
                                font.pixelSize: Math.round(win.font.pixelSize * 0.8)
                            }
                        }
                        Repeater {
                            model: blockSection.modelData.gauges
                            delegate: GaugeRow {
                                required property var modelData
                                Layout.fillWidth: true
                                gauge: modelData
                                objectName: "usageGauge-" + modelData.id
                            }
                        }
                        RowLayout {
                            visible: blockSection.modelData["creditBalance"] !== undefined
                            Layout.fillWidth: true
                            spacing: 8
                            Label {
                                Layout.fillWidth: true
                                text: qsTr("Credits balance")
                            }
                            Label {
                                objectName: "usageBlockBalance-" + blockSection.modelData.id
                                text: blockSection.modelData["creditBalance"] || ""
                            }
                        }
                        Repeater {
                            model: blockSection.modelData.notes
                            delegate: Label {
                                required property string modelData
                                Layout.fillWidth: true
                                wrapMode: Text.Wrap
                                text: modelData
                                color: theme.colors.muted
                            }
                        }
                    }
                }

                ColumnLayout {
                    visible: sheet.credits.length > 0
                    Layout.fillWidth: true
                    spacing: 4
                    SectionTitle { text: qsTr("Credits") }
                    Repeater {
                        model: sheet.credits
                        delegate: Label {
                            required property string modelData
                            Layout.fillWidth: true
                            wrapMode: Text.Wrap
                            text: modelData
                        }
                    }
                }

                ColumnLayout {
                    visible: sheet.chatRows.length > 0
                    Layout.fillWidth: true
                    spacing: 4
                    SectionTitle { text: qsTr("This Chat") }
                    Repeater {
                        model: sheet.chatRows
                        delegate: ColumnLayout {
                            id: chatRow
                            required property var modelData
                            Layout.fillWidth: true
                            spacing: 3
                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 8
                                Label {
                                    Layout.fillWidth: true
                                    text: chatRow.modelData.label
                                }
                                ColumnLayout {
                                    spacing: 0
                                    Label {
                                        objectName: "usageChatValue-" + chatRow.modelData.label
                                        Layout.alignment: Qt.AlignRight
                                        text: chatRow.modelData.value
                                    }
                                    Label {
                                        visible: (chatRow.modelData.note || "").length > 0
                                        text: chatRow.modelData.note || ""
                                        color: theme.colors.muted
                                        font.pixelSize: Math.round(win.font.pixelSize * 0.85)
                                        Layout.alignment: Qt.AlignRight
                                        wrapMode: Text.Wrap
                                    }
                                }
                            }
                            Item {
                                visible: chatRow.modelData.bar >= 0
                                Layout.fillWidth: true
                                Layout.preferredHeight: 6
                                Rectangle { anchors.fill: parent; radius: 3; color: theme.colors.selection }
                                Rectangle {
                                    height: parent.height
                                    width: parent.width * Math.max(0, Math.min(1, chatRow.modelData.bar))
                                    radius: 3
                                    color: theme.accent
                                }
                            }
                        }
                    }
                }

                BalanceSection {
                    visible: !sheet.balancesFirst
                    shown: sheet.shownBalances
                    quiet: sheet.quietBalances
                }

                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.topMargin: 8
                    spacing: 4
                    Button {
                        objectName: "usageReportButton"
                        flat: true
                        font.capitalization: Font.MixedCase
                        text: qsTr("Full Usage Report")
                        onClicked: {
                            backend.loadUsageReport()
                            reportPopup.open()
                        }
                    }
                    Label {
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        text: qsTr("Hermes’s full usage report for this chat, asked live from its provider.")
                        color: theme.colors.muted
                        font.pixelSize: Math.round(win.font.pixelSize * 0.85)
                    }
                }
                Item { Layout.preferredHeight: 12 }
            }
        }
    }

    Popup {
        id: reportPopup
        objectName: "usageReportPopup"
        modal: true
        focus: true
        padding: 16
        width: Math.min(sheet.width - 40, 560)
        height: Math.min(sheet.height - 40, 520)
        anchors.centerIn: parent
        background: Rectangle {
            color: theme.background
            border.color: theme.colors.selection
            radius: theme.radius
        }
        ColumnLayout {
            anchors.fill: parent
            spacing: 8
            RowLayout {
                Layout.fillWidth: true
                Label {
                    Layout.fillWidth: true
                    text: qsTr("Usage Report")
                    font.bold: true
                    font.pixelSize: 17
                }
                Button {
                    objectName: "usageReportDone"
                    flat: true
                    font.capitalization: Font.MixedCase
                    text: qsTr("Done")
                    onClicked: reportPopup.close()
                }
            }
            RowLayout {
                visible: backend.usageReportBusy
                spacing: 8
                BusyIndicator { running: backend.usageReportBusy; implicitWidth: 16; implicitHeight: 16 }
                Label { text: qsTr("Asking your gateway…"); color: theme.colors.muted }
            }
            Label {
                objectName: "usageReportError"
                visible: backend.usageReportError.length > 0
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: theme.colors.red
                text: backend.usageReportError
            }
            ScrollView {
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                contentWidth: availableWidth
                TextEdit {
                    objectName: "usageReportText"
                    Layout.fillWidth: true
                    width: parent.width
                    text: backend.usageReportText
                    readOnly: true
                    selectByMouse: true
                    wrapMode: TextEdit.WrapAnywhere
                    color: theme.foreground
                    font.family: "monospace"
                    font.pixelSize: 12
                }
            }
        }
    }
}
