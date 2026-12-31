// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// A bot's product cards or its order card (HQ's spec 3x-shopping), drawn from the add-on's tool call. A product card
// opens its page, which holds Buy and Notify Me; the order card holds Cancel and Pay, and nothing is paid without
// Pay. Every button sends the bot an ordinary message, so the card reads the same after a restart.
ColumnLayout {
    id: shopping
    required property var card
    required property string name
    readonly property bool isOrder: card.kind === "order"
    readonly property var products: card.products || []
    objectName: name
    spacing: 6

    // ---- product cards
    Label {
        visible: !shopping.isOrder && (shopping.card.note || "").length > 0
        Layout.fillWidth: true
        wrapMode: Text.Wrap
        text: shopping.card.note || ""
    }

    // One product: one wide card with its Buy button (it's the whole answer).
    Loader {
        Layout.fillWidth: true
        active: !shopping.isOrder && shopping.products.length === 1
        visible: active
        sourceComponent: ProductTile {
            product: shopping.products[0]
            wide: true
            index: 0
        }
    }
    // Two to eight: side by side, in a row that scrolls sideways.
    ListView {
        id: strip
        objectName: shopping.name + "-strip"
        visible: !shopping.isOrder && shopping.products.length >= 2 && shopping.products.length <= 8
        Layout.fillWidth: true
        Layout.preferredHeight: visible ? 236 : 0
        orientation: ListView.Horizontal
        spacing: 8
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        model: visible ? shopping.products : []
        delegate: ProductTile {
            required property var modelData
            required property int index
            product: modelData
            width: shopping.products.length === 2 ? (strip.width - 8) / 2 : 180
            height: strip.height
        }
        ScrollBar.horizontal: ScrollBar { policy: ScrollBar.AsNeeded }
    }
    // Nine to twelve: compact rows, the first five, then the rest on asking.
    ColumnLayout {
        id: rows
        visible: !shopping.isOrder && shopping.products.length > 8
        Layout.fillWidth: true
        spacing: 2
        property bool open: false
        Repeater {
            model: rows.visible ? (rows.open ? shopping.products : shopping.products.slice(0, 5)) : []
            delegate: ItemDelegate {
                required property var modelData
                required property int index
                objectName: shopping.name + "-row-" + index
                Layout.fillWidth: true
                onClicked: page.show(modelData)
                contentItem: RowLayout {
                    spacing: 8
                    Label {
                        Layout.fillWidth: true
                        text: modelData.title
                        elide: Text.ElideRight
                    }
                    Label {
                        text: modelData.priceText
                        font.bold: true
                    }
                    Label {
                        text: modelData.store
                        color: theme.colors.muted
                        Layout.maximumWidth: 140
                        elide: Text.ElideRight
                    }
                }
            }
        }
        Button {
            objectName: shopping.name + "-more"
            visible: shopping.products.length > 5
            flat: true
            text: rows.open ? qsTr("Show Less") : qsTr("%n more", "", shopping.products.length - 5)
            onClicked: rows.open = !rows.open
        }
    }
    // Follow-ups: sent as your message when pressed, offered only until you write again.
    Flow {
        visible: !shopping.isOrder && (shopping.card.followUps || []).length > 0
        Layout.fillWidth: true
        spacing: 6
        Repeater {
            model: shopping.card.followUps || []
            delegate: Button {
                required property string modelData
                required property int index
                objectName: shopping.name + "-follow-" + index
                text: modelData
                onClicked: backend.answerCard(modelData)
            }
        }
    }

    // ---- the order card
    Rectangle {
        visible: shopping.isOrder
        Layout.fillWidth: true
        implicitHeight: order.implicitHeight + 24
        radius: theme.radius
        color: theme.colors.selection
        border.color: shopping.card.waiting ? theme.accent : "transparent"
        ColumnLayout {
            id: order
            anchors.fill: parent
            anchors.margins: 12
            spacing: 6
            Label {
                Layout.fillWidth: true
                font.bold: true
                text: shopping.isOrder ? qsTr("Order from %1").arg(shopping.card.store) : ""
                elide: Text.ElideRight
            }
            Repeater {
                model: shopping.isOrder ? shopping.card.items : []
                delegate: RowLayout {
                    id: orderLine
                    required property var modelData
                    required property int index
                    // A line opens its product's page while the card waits for Pay.
                    readonly property bool opens: !!modelData.page
                    objectName: shopping.name + "-line-" + index
                    Layout.fillWidth: true
                    spacing: 8
                    Label {
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        color: orderLine.opens ? theme.accent : theme.foreground
                        text: (modelData.qty > 1 ? modelData.qty + " × " : "") + modelData.title
                              + (modelData.detail.length > 0 ? "\n" + modelData.detail : "")
                    }
                    Label { text: modelData.priceText }
                    Label {
                        visible: orderLine.opens
                        color: theme.colors.muted
                        text: "›"
                    }
                    function openPage() { page.show(modelData.page) }
                    TapHandler {
                        enabled: orderLine.opens
                        cursorShape: Qt.PointingHandCursor
                        onTapped: orderLine.openPage()
                    }
                }
            }
            Rectangle {
                Layout.fillWidth: true
                implicitHeight: 1
                color: theme.colors.muted
                opacity: 0.4
            }
            Repeater {
                model: shopping.isOrder ? shopping.card.charges : []
                delegate: RowLayout {
                    required property var modelData
                    Layout.fillWidth: true
                    Label {
                        Layout.fillWidth: true
                        color: theme.colors.muted
                        text: modelData.label
                    }
                    Label {
                        color: theme.colors.muted
                        text: modelData.amountText
                    }
                }
            }
            RowLayout {
                Layout.fillWidth: true
                Label {
                    Layout.fillWidth: true
                    font.bold: true
                    text: qsTr("Total")
                }
                Label {
                    objectName: shopping.name + "-total"
                    font.bold: true
                    text: shopping.card.totalText || ""
                }
            }
            Repeater {
                model: shopping.isOrder ? [
                    { label: qsTr("Ship to"), value: [shopping.card.shipName, shopping.card.shipAddress].filter(s => s && s.length > 0).join(", ") },
                    { label: qsTr("Pay with"), value: shopping.card.payWith },
                    { label: qsTr("Arrives"), value: shopping.card.arrives },
                    { label: qsTr("Approve at"), value: shopping.card.approveTarget }
                ].filter(f => f.value && f.value.length > 0) : []
                delegate: RowLayout {
                    required property var modelData
                    Layout.fillWidth: true
                    spacing: 12
                    Label {
                        color: theme.colors.muted
                        text: modelData.label
                    }
                    Label {
                        Layout.fillWidth: true
                        horizontalAlignment: Text.AlignRight
                        wrapMode: Text.Wrap
                        text: modelData.value
                    }
                }
            }
            Label {
                visible: (shopping.card.note || "").length > 0
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: theme.colors.muted
                font.pixelSize: 12
                text: shopping.card.note || ""
            }
            // Waiting: Cancel and Pay. Settled: what happened.
            RowLayout {
                visible: shopping.card.waiting === true
                Layout.fillWidth: true
                Layout.topMargin: 4
                spacing: 8
                Item { Layout.fillWidth: true }
                Button {
                    objectName: shopping.name + "-cancel"
                    text: qsTr("Cancel")
                    onClicked: backend.answerCard(shopping.card.cancelMessage)
                }
                AccentButton {
                    objectName: shopping.name + "-pay"
                    text: shopping.card.payLabel || ""
                    Accessible.name: (shopping.card.approveUrl || "").length > 0
                                     ? qsTr("Approve %1 in %2").arg(shopping.card.totalText).arg(shopping.card.payLabel.replace(/^.* in /, ""))
                                     : shopping.card.payLabel || ""
                    onClicked: backend.answerOrder(shopping.card.payMessage, shopping.card.approveUrl || "")
                }
            }
            Label {
                objectName: shopping.name + "-status"
                visible: shopping.card.waiting === false
                Layout.fillWidth: true
                color: shopping.card.state === "approved" ? theme.colors.green : theme.colors.muted
                text: shopping.card.statusText || ""
            }
        }
    }

    // One product's card: photo, name, price (the old one struck), store, rating and a badge.
    component ProductTile: Rectangle {
        id: tile
        required property var product
        property bool wide: false
        property int index: 0
        objectName: shopping.name + "-product-" + index
        implicitHeight: tileColumn.implicitHeight + 20
        radius: theme.radius
        color: theme.colors.selection
        TapHandler { onTapped: page.show(tile.product) }
        HoverHandler { cursorShape: Qt.PointingHandCursor }
        ColumnLayout {
            id: tileColumn
            anchors.fill: parent
            anchors.margins: 10
            spacing: 3
            Item {
                Layout.fillWidth: true
                Layout.preferredHeight: tile.wide ? 160 : 100
                Image {
                    id: photo
                    anchors.fill: parent
                    visible: status === Image.Ready
                    source: tile.product.image || ""
                    fillMode: Image.PreserveAspectFit
                    asynchronous: true
                    sourceSize.height: 320
                }
                Label {
                    anchors.centerIn: parent
                    visible: photo.status !== Image.Ready
                    text: "\u{1F6CD}"
                    font.pixelSize: 28
                    opacity: 0.4
                }
                Label {
                    visible: tile.product.badge.length > 0
                    anchors.left: parent.left
                    anchors.top: parent.top
                    padding: 3
                    leftPadding: 6
                    rightPadding: 6
                    text: tile.product.badge
                    font.pixelSize: 11
                    color: theme.accentForeground
                    background: Rectangle { radius: 4; color: theme.accent }
                }
            }
            Label {
                Layout.fillWidth: true
                text: tile.product.title
                elide: Text.ElideRight
                maximumLineCount: tile.wide ? 2 : 1
                wrapMode: tile.wide ? Text.Wrap : Text.NoWrap
            }
            RowLayout {
                spacing: 6
                Label {
                    text: tile.product.priceText.length > 0 ? tile.product.priceText : tile.product.stockText
                    font.bold: true
                }
                Label {
                    visible: tile.product.wasText.length > 0
                    text: tile.product.wasText
                    font.strikeout: true
                    color: theme.colors.muted
                }
            }
            Label {
                Layout.fillWidth: true
                color: theme.colors.muted
                elide: Text.ElideRight
                text: [tile.product.store, tile.product.ratingText.length > 0 ? "★ " + tile.product.ratingText : ""]
                      .filter(s => s.length > 0).join(" · ")
            }
            RowLayout {
                visible: tile.wide
                Layout.fillWidth: true
                Layout.topMargin: 4
                Item { Layout.fillWidth: true }
                AccentButton {
                    objectName: shopping.name + "-buy"
                    enabled: tile.product.asked.length === 0
                    text: tile.product.asked.length > 0 ? tile.product.asked : tile.product.buyable ? qsTr("Buy") : qsTr("Notify Me")
                    onClicked: backend.answerCard(tile.product.buyable ? tile.product.buyMessage : tile.product.watchStockMessage)
                }
            }
        }
    }

    // The product page: photos, price, the options the bot chose, why it fits, where to buy, details, and Buy.
    Popup {
        id: page
        objectName: shopping.name + "-page"
        property var product: ({})
        function show(p) {
            product = p
            photoIndex = 0
            open()
        }
        property int photoIndex: 0
        parent: Overlay.overlay
        modal: true
        focus: true
        anchors.centerIn: parent
        width: Math.min(560, (parent ? parent.width : 600) - 48)
        height: Math.min(pageColumn.implicitHeight + 40, (parent ? parent.height : 700) - 48)
        padding: 20
        background: Rectangle { radius: theme.radius; color: theme.background; border.color: theme.colors.selection }
        Flickable {
            anchors.fill: parent
            contentHeight: pageColumn.implicitHeight
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar {}
            ColumnLayout {
                id: pageColumn
                width: parent.width
                spacing: 8
                readonly property var p: page.product
                readonly property var images: p.images || []
                Image {
                    visible: pageColumn.images.length > 0 && status === Image.Ready
                    Layout.fillWidth: true
                    Layout.preferredHeight: visible ? 240 : 0
                    source: pageColumn.images.length > 0 ? pageColumn.images[page.photoIndex % pageColumn.images.length] : ""
                    fillMode: Image.PreserveAspectFit
                    asynchronous: true
                    TapHandler { onTapped: page.photoIndex = page.photoIndex + 1 }
                }
                Label {
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    font.bold: true
                    font.pixelSize: 17
                    text: pageColumn.p.title || ""
                }
                RowLayout {
                    spacing: 8
                    Label {
                        text: pageColumn.p.priceText || pageColumn.p.stockText || ""
                        font.bold: true
                        font.pixelSize: 17
                    }
                    Label {
                        visible: (pageColumn.p.wasText || "").length > 0
                        text: pageColumn.p.wasText || ""
                        font.strikeout: true
                        color: theme.colors.muted
                    }
                    Label {
                        visible: (pageColumn.p.ratingText || "").length > 0
                        text: "★ " + (pageColumn.p.ratingText || "")
                        color: theme.colors.muted
                    }
                }
                Label {
                    Layout.fillWidth: true
                    color: theme.colors.muted
                    wrapMode: Text.Wrap
                    text: [pageColumn.p.store, pageColumn.p.delivery, (pageColumn.p.priceText || "").length > 0 ? pageColumn.p.stockText : ""]
                          .filter(s => s && s.length > 0).join(" · ")
                }
                Label {
                    visible: (pageColumn.p.optionsText || "").length > 0
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    text: pageColumn.p.optionsText || ""
                }
                // One main button: Buy, or Notify Me when it's out of stock; the price watch under it.
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 4
                    AccentButton {
                        objectName: shopping.name + "-page-buy"
                        Layout.fillWidth: true
                        enabled: (pageColumn.p.asked || "").length === 0
                        text: pageColumn.p.buyable ? qsTr("Buy") : qsTr("Notify Me")
                        onClicked: {
                            backend.answerCard(pageColumn.p.buyable ? pageColumn.p.buyMessage : pageColumn.p.watchStockMessage)
                            page.close()
                        }
                    }
                    Button {
                        objectName: shopping.name + "-page-watch"
                        visible: pageColumn.p.buyable === true && (pageColumn.p.watchPriceMessage || "").length > 0
                        Layout.fillWidth: true
                        flat: true
                        enabled: (pageColumn.p.asked || "").length === 0
                        text: qsTr("Notify Me of a Price Drop")
                        onClicked: {
                            backend.answerCard(pageColumn.p.watchPriceMessage)
                            page.close()
                        }
                    }
                    Label {
                        objectName: shopping.name + "-page-asked"
                        visible: (pageColumn.p.asked || "").length > 0
                        Layout.alignment: Qt.AlignHCenter
                        color: theme.colors.muted
                        text: pageColumn.p.asked || ""
                    }
                }
                Label {
                    visible: (pageColumn.p.why || []).length > 0 || (pageColumn.p.caution || []).length > 0
                    font.bold: true
                    text: qsTr("Why It Fits")
                }
                Repeater {
                    model: (pageColumn.p.why || []).concat((pageColumn.p.caution || []).map(c => "⚠ " + c))
                    delegate: Label {
                        required property string modelData
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        text: "• " + modelData
                    }
                }
                Label {
                    visible: (pageColumn.p.offers || []).length > 0
                    font.bold: true
                    text: qsTr("Where to Buy")
                }
                Repeater {
                    model: [{ store: pageColumn.p.store, url: pageColumn.p.url, priceText: pageColumn.p.priceText, wasText: "", stockText: "", delivery: pageColumn.p.delivery }]
                           .concat(pageColumn.p.offers || []).filter(o => (pageColumn.p.offers || []).length > 0 && o.store)
                    delegate: ItemDelegate {
                        required property var modelData
                        required property int index
                        objectName: shopping.name + "-offer-" + index
                        Layout.fillWidth: true
                        onClicked: backend.openShoppingLink(modelData.url)
                        contentItem: RowLayout {
                            Label {
                                Layout.fillWidth: true
                                elide: Text.ElideRight
                                text: modelData.store + ((modelData.delivery || "").length > 0 ? " · " + modelData.delivery : "")
                            }
                            Label { text: modelData.priceText || modelData.stockText || "" }
                        }
                    }
                }
                Label {
                    visible: (pageColumn.p.specs || []).length > 0
                    font.bold: true
                    text: qsTr("Details")
                }
                Repeater {
                    model: pageColumn.p.specs || []
                    delegate: RowLayout {
                        required property var modelData
                        Layout.fillWidth: true
                        Label {
                            color: theme.colors.muted
                            text: modelData.label
                        }
                        Label {
                            Layout.fillWidth: true
                            horizontalAlignment: Text.AlignRight
                            wrapMode: Text.Wrap
                            text: modelData.value
                        }
                    }
                }
                Button {
                    objectName: shopping.name + "-page-open"
                    flat: true
                    text: qsTr("Open at %1").arg(pageColumn.p.host || "")
                    onClicked: backend.openShoppingLink(pageColumn.p.url)
                }
            }
        }
    }
}
