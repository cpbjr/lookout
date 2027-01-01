// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// The Nous Marketplace (HQ 2's Marketplace): the skills and plugins Nous Research lists for Hermes. Shelves to
// browse, search and filters, and a listing's page with its README and Install for the bot Capabilities shows.
Item {
    id: view
    objectName: "marketplaceView"
    readonly property var market: backend.marketplace
    readonly property var open: market.detail

    // A listing in a list: its name, its first line, and who publishes it.
    component ListingRow: ItemDelegate {
        id: listing
        required property var entry
        width: ListView.view ? ListView.view.width : parent.width
        Layout.fillWidth: true
        objectName: "market-" + entry.key
        onClicked: view.market.open(entry.key)
        contentItem: ColumnLayout {
            spacing: 2
            RowLayout {
                Layout.fillWidth: true
                Label {
                    Layout.fillWidth: true
                    text: listing.entry.name
                    font.bold: true
                    elide: Text.ElideRight
                }
                Label {
                    text: (listing.entry.kind === "Skill" ? qsTr("Skill") : qsTr("Plugin")) + "  ·  " + listing.entry.tier
                    color: theme.colors.muted
                    font.pixelSize: 12
                }
            }
            Label {
                Layout.fillWidth: true
                visible: text.length > 0
                text: listing.entry.line
                color: theme.colors.muted
                elide: Text.ElideRight
            }
        }
    }

    ScrollView {
        id: scroller
        anchors.fill: parent
        contentWidth: availableWidth
        clip: true
        visible: !view.open.key

        ColumnLayout {
            width: scroller.availableWidth
            spacing: 8

            RowLayout {
                Layout.fillWidth: true
                Layout.leftMargin: 16
                Layout.rightMargin: 16
                TextField {
                    objectName: "marketSearch"
                    Layout.fillWidth: true
                    placeholderText: qsTr("Search the Marketplace")
                    text: view.market.query
                    onTextEdited: view.market.query = text
                    selectByMouse: true
                }
                ComboBox {
                    objectName: "marketKind"
                    readonly property var keys: ["", "Skill", "Plugin"]
                    model: [qsTr("Skills and Plugins"), qsTr("Skills"), qsTr("Plugins")]
                    currentIndex: Math.max(0, keys.indexOf(view.market.kind))
                    onActivated: (i) => view.market.kind = keys[i]
                }
                ComboBox {
                    objectName: "marketTier"
                    readonly property var keys: ["", "Official", "Certified", "Community"]
                    model: [qsTr("Any Tier"), qsTr("Official"), qsTr("Certified"), qsTr("Community")]
                    currentIndex: Math.max(0, keys.indexOf(view.market.tier))
                    onActivated: (i) => view.market.tier = keys[i]
                }
                ComboBox {
                    objectName: "marketSort"
                    readonly property var keys: ["Featured", "Stars", "Newest", "Updated", "Name"]
                    model: [qsTr("Featured"), qsTr("Stars"), qsTr("Newest"), qsTr("Updated"), qsTr("Name")]
                    currentIndex: Math.max(0, keys.indexOf(view.market.sort))
                    onActivated: (i) => view.market.sort = keys[i]
                }
                Button {
                    objectName: "marketRefresh"
                    flat: true
                    font.capitalization: Font.MixedCase
                    text: qsTr("Refresh")
                    enabled: !view.market.loading
                    onClicked: view.market.load(true)
                }
            }
            Repeater {
                model: view.market.unavailable
                delegate: Label {
                    required property string modelData
                    Layout.leftMargin: 16
                    color: theme.colors.muted
                    text: modelData
                }
            }
            BusyIndicator {
                Layout.alignment: Qt.AlignHCenter
                visible: view.market.loading
                running: visible
            }
            RowLayout {
                Layout.leftMargin: 16
                visible: view.market.error.length > 0
                Label {
                    objectName: "marketError"
                    color: theme.colors.red
                    text: view.market.error
                }
                Button {
                    flat: true
                    font.capitalization: Font.MixedCase
                    text: qsTr("Try Again")
                    onClicked: view.market.load(true)
                }
            }

            // Browsing: Featured, then a shelf per category.
            Repeater {
                objectName: "marketShelves"
                model: view.market.shelves
                delegate: ColumnLayout {
                    id: shelf
                    required property var modelData
                    Layout.fillWidth: true
                    Layout.leftMargin: 8
                    Layout.rightMargin: 8
                    spacing: 0
                    RowLayout {
                        Layout.fillWidth: true
                        Layout.leftMargin: 8
                        Label {
                            Layout.fillWidth: true
                            text: shelf.modelData.title
                            font.bold: true
                        }
                        Button {
                            objectName: "marketSeeAll-" + shelf.modelData.title
                            visible: shelf.modelData.category.length > 0 && shelf.modelData.count > shelf.modelData.rows.length
                            flat: true
                            font.capitalization: Font.MixedCase
                            text: qsTr("See All %1").arg(shelf.modelData.count || 0)
                            onClicked: view.market.seeAll(shelf.modelData.category)
                        }
                    }
                    Repeater {
                        model: shelf.modelData.rows
                        delegate: ListingRow {
                            required property var modelData
                            entry: modelData
                        }
                    }
                }
            }

            // Searching or narrowed: the matches, twenty to a page.
            RowLayout {
                Layout.leftMargin: 16
                Layout.rightMargin: 16
                visible: !view.market.browsing && !view.market.loading
                Label {
                    objectName: "marketCount"
                    Layout.fillWidth: true
                    color: theme.colors.muted
                    text: view.market.total === 0 ? qsTr("Nothing in the Marketplace matches.")
                                                  : qsTr("%n listings", "", view.market.total)
                }
                Button {
                    objectName: "marketCategoryClear"
                    visible: view.market.category.length > 0
                    flat: true
                    font.capitalization: Font.MixedCase
                    text: view.market.category + "  ✕"
                    onClicked: view.market.category = ""
                }
                Button {
                    objectName: "marketClear"
                    flat: true
                    font.capitalization: Font.MixedCase
                    text: qsTr("Clear Filters")
                    onClicked: view.market.clearFilters()
                }
            }
            Repeater {
                objectName: "marketRows"
                model: view.market.browsing ? [] : view.market.rows
                delegate: ListingRow {
                    required property var modelData
                    Layout.leftMargin: 8
                    Layout.rightMargin: 8
                    entry: modelData
                }
            }
            RowLayout {
                Layout.alignment: Qt.AlignHCenter
                visible: !view.market.browsing && view.market.pages > 1
                Button {
                    objectName: "marketPrevious"
                    flat: true
                    font.capitalization: Font.MixedCase
                    text: qsTr("Previous")
                    enabled: view.market.page > 1
                    onClicked: view.market.setPage(view.market.page - 1)
                }
                Label { text: qsTr("Page %1 of %2").arg(view.market.page).arg(view.market.pages) }
                Button {
                    objectName: "marketNext"
                    flat: true
                    font.capitalization: Font.MixedCase
                    text: qsTr("Next")
                    enabled: view.market.page < view.market.pages
                    onClicked: view.market.setPage(view.market.page + 1)
                }
            }
            Label {
                Layout.leftMargin: 16
                Layout.rightMargin: 16
                Layout.bottomMargin: 16
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: theme.colors.muted
                font.pixelSize: 12
                text: qsTr("From Nous Research's public catalogs. Lookout reads them itself; your searches stay on this computer.")
            }
        }
    }

    // A listing's page.
    ScrollView {
        id: page
        objectName: "marketDetail"
        anchors.fill: parent
        contentWidth: availableWidth
        clip: true
        visible: !!view.open.key

        ColumnLayout {
            width: page.availableWidth
            spacing: 8
            Button {
                objectName: "marketBack"
                Layout.leftMargin: 8
                flat: true
                font.capitalization: Font.MixedCase
                text: qsTr("‹ Marketplace")
                onClicked: view.market.close()
            }
            Label {
                objectName: "marketDetailName"
                Layout.leftMargin: 16
                text: view.open.name || ""
                font.pixelSize: 20
                font.bold: true
            }
            Label {
                Layout.leftMargin: 16
                Layout.rightMargin: 16
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: theme.colors.muted
                text: [view.open.kind === "Skill" ? qsTr("Skill") : qsTr("Plugin"), view.open.tier, view.open.author, view.open.category,
                       view.open.version ? qsTr("Version %1").arg(view.open.version) : ""].filter(s => !!s).join("  ·  ")
            }
            Label {
                Layout.leftMargin: 16
                Layout.rightMargin: 16
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: view.open.description || ""
            }
            Label {
                Layout.leftMargin: 16
                Layout.rightMargin: 16
                Layout.fillWidth: true
                visible: text.length > 0
                wrapMode: Text.Wrap
                color: theme.colors.muted
                text: (view.open.requirements || []).length > 0 ? qsTr("Needs: %1").arg(view.open.requirements.join(", ")) : ""
            }
            Label {
                Layout.leftMargin: 16
                Layout.rightMargin: 16
                Layout.fillWidth: true
                visible: text.length > 0
                wrapMode: Text.Wrap
                color: theme.colors.muted
                text: (view.open.tags || []).join("  ·  ")
            }
            Label {
                Layout.leftMargin: 16
                Layout.rightMargin: 16
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                font.pixelSize: 12
                color: theme.colors.muted
                text: view.open.kind === "Skill"
                      ? qsTr("Installing makes these instructions available to %1. Read them and install only skills you trust.").arg(backend.capabilities.botName)
                      : view.open.reviewed ? qsTr("Installs the exact commit Nous reviewed, from %1.").arg(view.open.source)
                                           : qsTr("Installs from %1. Nous hasn't pinned a reviewed commit for it.").arg(view.open.source)
            }
            Button {
                objectName: "marketInstall"
                Layout.leftMargin: 16
                highlighted: true
                font.capitalization: Font.MixedCase
                enabled: backend.status === "connected" && !backend.capabilities.installing
                text: qsTr("Install for %1…").arg(backend.capabilities.botName)
                onClicked: view.market.install()
            }
            BusyIndicator {
                Layout.alignment: Qt.AlignHCenter
                visible: !!view.open.readmeLoading
                running: visible
            }
            Label {
                Layout.leftMargin: 16
                visible: (view.open.readmeError || "").length > 0
                color: theme.colors.muted
                text: view.open.readmeError || ""
            }
            TextEdit {
                objectName: "marketReadme"
                Layout.leftMargin: 16
                Layout.rightMargin: 16
                Layout.bottomMargin: 16
                Layout.fillWidth: true
                visible: (view.open.readme || "").length > 0
                readOnly: true
                selectByMouse: true
                wrapMode: TextEdit.Wrap
                textFormat: TextEdit.MarkdownText
                color: theme.foreground
                text: view.open.readme || ""
                onLinkActivated: (link) => Qt.openUrlExternally(link)
            }
        }
    }
}
