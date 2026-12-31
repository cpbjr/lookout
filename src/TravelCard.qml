// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// A bot's flight or hotel options (HQ's TravelCards), drawn from the add-on's show_flights or show_hotels call. An
// option opens its details, which hold Book and Watch Price; each sends the bot an ordinary message, and the bot
// confirms the total with you before it pays.
ColumnLayout {
    id: travel
    required property var card
    required property string name
    readonly property bool hotels: card.kind === "hotels"
    readonly property var options: card.options || []
    objectName: name
    spacing: 6

    Label {
        visible: (travel.card.header || "").length > 0
        Layout.fillWidth: true
        font.bold: true
        elide: Text.ElideRight
        text: travel.card.header || ""
    }
    Label {
        visible: (travel.card.note || "").length > 0
        Layout.fillWidth: true
        wrapMode: Text.Wrap
        text: travel.card.note || ""
    }
    Label {
        visible: (travel.card.relaxed || []).length > 0
        Layout.fillWidth: true
        wrapMode: Text.Wrap
        color: theme.colors.muted
        font.pixelSize: 12
        text: qsTr("No exact match, so these relax: %1").arg((travel.card.relaxed || []).join(", "))
    }

    // Flights: one row each, its times, airline, stops and fare.
    Repeater {
        model: travel.hotels ? [] : travel.options
        delegate: ItemDelegate {
            required property var modelData
            required property int index
            objectName: travel.name + "-option-" + index
            Layout.fillWidth: true
            onClicked: details.show(modelData)
            background: Rectangle { radius: theme.radius; color: theme.colors.selection }
            contentItem: RowLayout {
                spacing: 10
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 1
                    Label {
                        Layout.fillWidth: true
                        font.bold: true
                        elide: Text.ElideRight
                        text: modelData.times.length > 0 ? modelData.times : modelData.route
                    }
                    Label {
                        Layout.fillWidth: true
                        color: theme.colors.muted
                        elide: Text.ElideRight
                        text: [modelData.airline, modelData.times.length > 0 && (travel.card.header || "").indexOf(modelData.route) < 0 ? modelData.route : "",
                               modelData.stops, modelData.duration].filter(s => s && s.length > 0).join(" · ")
                    }
                }
                Label {
                    visible: modelData.badge.length > 0
                    padding: 3
                    leftPadding: 6
                    rightPadding: 6
                    text: modelData.badge
                    font.pixelSize: 11
                    color: theme.accentForeground
                    background: Rectangle { radius: 4; color: theme.accent }
                }
                ColumnLayout {
                    spacing: 0
                    Label {
                        Layout.alignment: Qt.AlignRight
                        font.bold: true
                        text: modelData.priceText
                    }
                    Label {
                        Layout.alignment: Qt.AlignRight
                        visible: modelData.asked.length > 0
                        color: theme.colors.muted
                        font.pixelSize: 11
                        text: modelData.asked
                    }
                }
            }
        }
    }

    // Hotels: a tile each, side by side, with the photo, stars, rating and the nightly rate.
    ListView {
        id: strip
        visible: travel.hotels
        Layout.fillWidth: true
        Layout.preferredHeight: visible ? 230 : 0
        orientation: ListView.Horizontal
        spacing: 8
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        model: travel.hotels ? travel.options : []
        ScrollBar.horizontal: ScrollBar { policy: ScrollBar.AsNeeded }
        delegate: Rectangle {
            id: tile
            required property var modelData
            required property int index
            objectName: travel.name + "-option-" + index
            width: travel.options.length === 1 ? strip.width : 200
            height: strip.height
            radius: theme.radius
            color: theme.colors.selection
            TapHandler { onTapped: details.show(tile.modelData) }
            HoverHandler { cursorShape: Qt.PointingHandCursor }
            ColumnLayout {
                anchors.fill: parent
                anchors.margins: 10
                spacing: 3
                Item {
                    Layout.fillWidth: true
                    Layout.preferredHeight: 100
                    Image {
                        id: photo
                        anchors.fill: parent
                        visible: status === Image.Ready
                        source: tile.modelData.image || ""
                        fillMode: Image.PreserveAspectCrop
                        asynchronous: true
                        sourceSize.height: 240
                        clip: true
                    }
                    Label {
                        anchors.centerIn: parent
                        visible: photo.status !== Image.Ready
                        text: "\u{1F3E8}"
                        font.pixelSize: 28
                        opacity: 0.4
                    }
                }
                Label {
                    Layout.fillWidth: true
                    elide: Text.ElideRight
                    text: tile.modelData.name
                }
                Label {
                    Layout.fillWidth: true
                    color: theme.colors.muted
                    elide: Text.ElideRight
                    text: [tile.modelData.stars > 0 ? "★".repeat(tile.modelData.stars) : "", tile.modelData.ratingText,
                           tile.modelData.neighborhood].filter(s => s.length > 0).join(" · ")
                }
                RowLayout {
                    spacing: 6
                    Label {
                        font.bold: true
                        text: tile.modelData.nightlyText || tile.modelData.totalText
                    }
                    Label {
                        visible: tile.modelData.wasText.length > 0
                        text: tile.modelData.wasText
                        font.strikeout: true
                        color: theme.colors.muted
                    }
                }
                Label {
                    visible: tile.modelData.freeCancel || tile.modelData.asked.length > 0
                    color: tile.modelData.asked.length > 0 ? theme.colors.muted : theme.colors.green
                    font.pixelSize: 11
                    text: tile.modelData.asked.length > 0 ? tile.modelData.asked : qsTr("Free cancellation")
                }
            }
        }
    }

    Flow {
        visible: (travel.card.followUps || []).length > 0
        Layout.fillWidth: true
        spacing: 6
        Repeater {
            model: travel.card.followUps || []
            delegate: Button {
                required property string modelData
                required property int index
                objectName: travel.name + "-follow-" + index
                text: modelData
                onClicked: backend.answerCard(modelData)
            }
        }
    }

    // An option's details: the fare's rules or the hotel's terms, why it fits, and Book with Watch Price under it.
    Popup {
        id: details
        property var option: ({})
        function show(o) {
            option = o
            open()
        }
        parent: Overlay.overlay
        modal: true
        focus: true
        anchors.centerIn: parent
        width: Math.min(520, (parent ? parent.width : 600) - 48)
        height: Math.min(detailColumn.implicitHeight + 40, (parent ? parent.height : 700) - 48)
        padding: 20
        background: Rectangle { radius: theme.radius; color: theme.background; border.color: theme.colors.selection }
        Flickable {
            anchors.fill: parent
            contentHeight: detailColumn.implicitHeight
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar {}
            ColumnLayout {
                id: detailColumn
                width: parent.width
                spacing: 8
                readonly property var o: details.option
                Image {
                    visible: travel.hotels && (detailColumn.o.image || "").length > 0 && status === Image.Ready
                    Layout.fillWidth: true
                    Layout.preferredHeight: visible ? 200 : 0
                    source: travel.hotels ? (detailColumn.o.image || "") : ""
                    fillMode: Image.PreserveAspectCrop
                    asynchronous: true
                    clip: true
                }
                Label {
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    font.bold: true
                    font.pixelSize: 17
                    text: travel.hotels ? (detailColumn.o.name || "")
                                        : [detailColumn.o.airline, detailColumn.o.flightNumber, detailColumn.o.route].filter(s => s && s.length > 0).join(" ")
                }
                Label {
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    color: theme.colors.muted
                    text: (travel.hotels ? [detailColumn.o.address, detailColumn.o.distance, detailColumn.o.ratingText]
                                         : [detailColumn.o.times, detailColumn.o.stops, detailColumn.o.duration, detailColumn.o.cabin, detailColumn.o.fareTier])
                          .filter(s => s && s.length > 0).join(" · ")
                }
                RowLayout {
                    spacing: 8
                    Label {
                        font.bold: true
                        font.pixelSize: 17
                        text: travel.hotels ? (detailColumn.o.nightlyText || detailColumn.o.totalText || "") : (detailColumn.o.priceText || "")
                    }
                    Label {
                        visible: travel.hotels && (detailColumn.o.nightlyText || "").length > 0 && (detailColumn.o.totalText || "").length > 0
                        color: theme.colors.muted
                        text: detailColumn.o.totalText || ""
                    }
                    Label {
                        visible: (detailColumn.o.wasText || "").length > 0
                        font.strikeout: true
                        color: theme.colors.muted
                        text: detailColumn.o.wasText || ""
                    }
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 4
                    AccentButton {
                        objectName: travel.name + "-book"
                        Layout.fillWidth: true
                        enabled: (detailColumn.o.asked || "").length === 0
                        text: detailColumn.o.bookLabel || qsTr("Book")
                        onClicked: {
                            backend.answerCard(detailColumn.o.bookMessage)
                            details.close()
                        }
                    }
                    Button {
                        objectName: travel.name + "-watch"
                        Layout.fillWidth: true
                        flat: true
                        enabled: (detailColumn.o.asked || "").length === 0
                        text: qsTr("Watch Price")
                        onClicked: {
                            backend.answerCard(detailColumn.o.watchMessage)
                            details.close()
                        }
                    }
                    Label {
                        visible: (detailColumn.o.asked || "").length > 0
                        Layout.alignment: Qt.AlignHCenter
                        color: theme.colors.muted
                        text: detailColumn.o.asked || ""
                    }
                    Label {
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        color: theme.colors.muted
                        font.pixelSize: 12
                        text: qsTr("Book asks the bot to check it and stop before paying, so you confirm the total first.")
                    }
                }
                // A flight's legs, or a hotel's terms.
                Repeater {
                    model: travel.hotels ? [] : (detailColumn.o.segments || [])
                    delegate: Label {
                        required property var modelData
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        text: [modelData.airline + " " + modelData.flightNumber, modelData.route, modelData.times, modelData.duration]
                              .filter(s => s.trim().length > 0).join(" · ")
                              + (modelData.layover.length > 0 ? "\n" + qsTr("Layover: %1").arg(modelData.layover) : "")
                    }
                }
                Repeater {
                    model: (travel.hotels
                            ? [[qsTr("Cancellation"), detailColumn.o.cancellation], [qsTr("Breakfast"), detailColumn.o.breakfast],
                               [qsTr("Amenities"), (detailColumn.o.amenities || []).join(", ")]]
                            : [[qsTr("Carry-on"), detailColumn.o.carryOn], [qsTr("Checked bag"), detailColumn.o.checkedBag],
                               [qsTr("Changes"), detailColumn.o.changeRule], [qsTr("Refunds"), detailColumn.o.refundRule]])
                           .filter(f => f[1] && f[1].length > 0)
                    delegate: RowLayout {
                        required property var modelData
                        Layout.fillWidth: true
                        spacing: 12
                        Label {
                            color: theme.colors.muted
                            text: modelData[0]
                        }
                        Label {
                            Layout.fillWidth: true
                            horizontalAlignment: Text.AlignRight
                            wrapMode: Text.Wrap
                            text: modelData[1]
                        }
                    }
                }
                Label {
                    visible: (detailColumn.o.why || []).length + (detailColumn.o.caution || []).length > 0
                    font.bold: true
                    text: qsTr("Why It Fits")
                }
                Repeater {
                    model: (detailColumn.o.why || []).concat((detailColumn.o.caution || []).map(c => "⚠ " + c))
                    delegate: Label {
                        required property string modelData
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        text: "• " + modelData
                    }
                }
                Button {
                    objectName: travel.name + "-open"
                    flat: true
                    text: qsTr("Open at %1").arg(detailColumn.o.host || "")
                    onClicked: backend.openShoppingLink(detailColumn.o.url)
                }
            }
        }
    }
}
