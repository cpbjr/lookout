// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// A CSV or TSV file as a grid (HQ 2's spreadsheet viewer): lettered columns over their headings, numbered rows,
// amounts on the right. Press a cell to read it whole in the bar above, with Copy; press a heading to sort by it
// (again for the other way); Filter keeps the rows with every word typed.
ColumnLayout {
    id: grid
    // A CSV file's sheet, or a workbook's sheets (book) with the one shown (page).
    property var sheet: ({})
    property var book: []
    property int page: 0
    readonly property var current: book.length > 0 ? book[Math.min(page, book.length - 1)] : sheet
    property string name: "sheet"
    property int sortColumn: -1
    property bool descending: false
    property int pickedRow: -1
    property int pickedColumn: -1
    property string pickedText: ""
    readonly property var columns: current.headers || []
    readonly property var widths: current.widths || []
    readonly property var amounts: current.amounts || []
    readonly property var letters: current.letters || []
    readonly property real charWidth: metrics.averageCharacterWidth
    readonly property real numberWidth: metrics.averageCharacterWidth * (String(current.total || 0).length + 2)
    readonly property var shownRows: backend.sheetRows(current, filter.text, sortColumn, descending)
    readonly property real rowWidth: {
        let w = numberWidth
        for (let i = 0; i < widths.length; ++i)
            w += widths[i] * charWidth + 12
        return w
    }
    spacing: 6
    onBookChanged: page = 0
    onCurrentChanged: {
        filter.text = ""
        sortColumn = -1
        descending = false
        pickedColumn = -1
    }
    onPageChanged: {
        sortColumn = -1
        descending = false
        pickedColumn = -1
    }

    function sortBy(column) {
        if (sortColumn === column)
            descending = !descending
        else {
            sortColumn = column
            descending = false
        }
    }
    function pick(row, column, text) {
        pickedRow = row
        pickedColumn = column
        pickedText = text
    }

    FontMetrics {
        id: metrics
        font: win.monoFont
    }

    // A workbook's sheets, as tabs, when it has more than one.
    TabBar {
        objectName: grid.name + "-sheets"
        Layout.fillWidth: true
        visible: grid.book.length > 1
        currentIndex: grid.page
        Repeater {
            model: grid.book.length > 1 ? grid.book : []
            delegate: TabButton {
                required property var modelData
                required property int index
                objectName: grid.name + "-sheet-" + index
                text: modelData.name
                width: implicitWidth
                font.capitalization: Font.MixedCase
                onClicked: grid.page = index
            }
        }
    }
    // The lines above the headings, such as the sheet's title.
    Repeater {
        model: grid.current.titles || []
        delegate: Label {
            required property var modelData
            required property int index
            objectName: grid.name + "-title-" + index
            Layout.fillWidth: true
            text: modelData
            font.bold: index === 0
            elide: Text.ElideRight
            textFormat: Text.PlainText
        }
    }
    RowLayout {
        Layout.fillWidth: true
        spacing: 8
        // The picked cell, as a spreadsheet's formula bar shows it.
        Label {
            objectName: grid.name + "-cellName"
            font: win.monoFont
            color: theme.colors.muted
            text: grid.pickedColumn >= 0 ? grid.letters[grid.pickedColumn] + grid.pickedRow : ""
        }
        Label {
            objectName: grid.name + "-cellText"
            Layout.fillWidth: true
            elide: Text.ElideRight
            textFormat: Text.PlainText
            text: grid.pickedColumn >= 0 ? grid.pickedText : qsTr("%n rows", "", grid.current.total || 0)
                  + (grid.current.cut ? " · " + qsTr("the first %n shown", "", grid.current.rows ? grid.current.rows.length : 0) : "")
            color: grid.pickedColumn >= 0 ? theme.foreground : theme.colors.muted
        }
        Button {
            objectName: grid.name + "-cellCopy"
            visible: grid.pickedColumn >= 0
            flat: true
            font.capitalization: Font.MixedCase
            text: qsTr("Copy")
            onClicked: backend.copyText(grid.pickedText)
        }
        TextField {
            id: filter
            objectName: grid.name + "-filter"
            Layout.preferredWidth: 180
            placeholderText: qsTr("Filter")
            selectByMouse: true
        }
    }

    Flickable {
        id: across
        Layout.fillWidth: true
        Layout.fillHeight: true
        clip: true
        contentWidth: Math.max(width, grid.rowWidth)
        contentHeight: height
        flickableDirection: Flickable.HorizontalFlick
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.horizontal: ScrollBar {}

        ColumnLayout {
            width: across.contentWidth
            height: across.height
            spacing: 0
            // Letters, then the headings: a press sorts.
            Row {
                Item { width: grid.numberWidth; height: 1 }
                Repeater {
                    model: grid.letters
                    delegate: Label {
                        required property int index
                        required property string modelData
                        width: grid.widths[index] * grid.charWidth + 12
                        horizontalAlignment: Text.AlignHCenter
                        font.pixelSize: 11
                        color: theme.colors.muted
                        text: modelData
                    }
                }
            }
            Row {
                Item { width: grid.numberWidth; height: 1 }
                Repeater {
                    model: grid.columns
                    delegate: ItemDelegate {
                        required property int index
                        required property string modelData
                        objectName: grid.name + "-heading-" + index
                        width: grid.widths[index] * grid.charWidth + 12
                        padding: 4
                        onClicked: grid.sortBy(index)
                        contentItem: Label {
                            text: modelData + (grid.sortColumn === index ? (grid.descending ? " ▾" : " ▴") : "")
                            font.bold: true
                            elide: Text.ElideRight
                            horizontalAlignment: grid.amounts[index] ? Text.AlignRight : Text.AlignLeft
                        }
                    }
                }
            }
            Rectangle {
                Layout.fillWidth: true
                implicitHeight: 1
                color: theme.colors.selection
            }
            ListView {
                id: rows
                objectName: grid.name + "-rows"
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                model: grid.shownRows
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: ScrollBar {}
                delegate: Row {
                    id: line
                    required property int index
                    required property var modelData
                    Label {
                        width: grid.numberWidth
                        font: win.monoFont
                        color: theme.colors.muted
                        horizontalAlignment: Text.AlignRight
                        rightPadding: 8
                        text: line.modelData.number
                    }
                    Repeater {
                        model: line.modelData.cells
                        delegate: ItemDelegate {
                            required property int index
                            required property string modelData
                            objectName: grid.name + "-cell-" + line.index + "-" + index
                            width: grid.widths[index] * grid.charWidth + 12
                            padding: 3
                            highlighted: grid.pickedRow === line.modelData.number && grid.pickedColumn === index
                            onClicked: grid.pick(line.modelData.number, index, modelData)
                            contentItem: Label {
                                text: modelData
                                textFormat: Text.PlainText
                                elide: Text.ElideRight
                                font: win.monoFont
                                horizontalAlignment: grid.amounts[index] ? Text.AlignRight : Text.AlignLeft
                            }
                        }
                    }
                }
            }
            Label {
                objectName: grid.name + "-nothing"
                visible: rows.count === 0
                Layout.fillWidth: true
                horizontalAlignment: Text.AlignHCenter
                color: theme.colors.muted
                text: qsTr("No rows match")
            }
        }
    }
}
