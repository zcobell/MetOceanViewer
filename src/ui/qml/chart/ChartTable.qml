// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Templates as T
import MetOceanViewer
import MetOceanViewer.Design

// The samples in the chart's window as a table (docs/chart-design.md §7.2): a
// column per shown series, a row per time, its head above the rows that scroll.
//
// One tab stop. ↑ ↓, Page Up, Page Down, Home and End move the current row,
// which is read out once the key has rested; + − and 0 zoom the window; ← →
// scroll the columns when they do not fit, down to their least width. When the rows change, the reader stays at the time they were at.
Item {
    id: table

    required property Chart chart
    // It says the window that the keys gave (ZoomKeys).
    required property ChartSurface surface

    // ← → have something to scroll.
    readonly property bool columnsScroll: table.columnsWidth + scrollMark.implicitWidth > table.width
    readonly property int columnCount: values.columns.length
    // Without a text; never set.
    property chartTableCell noCell
    readonly property real columnWidth: {
        const room = table.width - scrollMark.implicitWidth - Tokens.tableTimeWidth;
        const even = Math.floor(room / Math.max(1, table.columnCount));
        return Math.max(Tokens.tableColumnMinWidth, Math.min(even, Tokens.tableColumnWidth));
    }
    readonly property real columnsWidth: Tokens.tableTimeWidth + table.columnCount * table.columnWidth

    function moveTo(row: int) {
        if (list.count === 0)
            return;
        list.currentIndex = Math.max(0, Math.min(row, list.count - 1));
        list.positionViewAtIndex(list.currentIndex, ListView.Contain);
    }

    function step(rows: int) {
        table.moveTo(list.currentIndex + rows);
        rested.restart();
    }

    function scrollColumns(by: int) {
        list.contentX = Math.max(0, Math.min(list.contentX + by * table.columnWidth, list.contentWidth - list.width));
    }

    ZoomKeys {
        id: zoom

        chart: table.chart
        surface: table.surface
    }

    focusPolicy: Qt.TabFocus
    // The Keyboard shortcuts dialog lists them (ShortcutsDialog.tableKeys): keep
    // it in step.
    Keys.onPressed: event => {
        // One with Ctrl, Alt or Meta is a shortcut's.
        if ((event.modifiers & ~(Qt.ShiftModifier | Qt.KeypadModifier)) !== 0) {
            event.accepted = false;
            return;
        }
        const page = Math.max(1, Math.floor(list.height / Tokens.tableRowHeight) - 1);
        event.accepted = true;
        switch (event.key) {
        case Qt.Key_Up:
            return table.step(-1);
        case Qt.Key_Down:
            return table.step(1);
        case Qt.Key_PageUp:
            return table.step(-page);
        case Qt.Key_PageDown:
            return table.step(page);
        case Qt.Key_Home:
            return table.step(-list.count);
        case Qt.Key_End:
            return table.step(list.count);
        case Qt.Key_Left:
            return table.scrollColumns(-1);
        case Qt.Key_Right:
            return table.scrollColumns(1);
        }
        event.accepted = zoom.press(event.key);
    }

    Accessible.role: Accessible.List
    Accessible.focusable: true
    // The window, and what is hidden.
    Accessible.description: table.chart.description

    Connections {
        target: table.surface

        // The window. The chart under this one has not the focus, and is still.
        function onAnnounced(text: string) {
            if (table.activeFocus)
                table.Accessible.announce(text);
        }
    }

    ChartTableModel {
        id: values

        chart: table.chart
        onTimesAboutToChange: place.keep()
        onTimesChanged: {
            // A row that the user went to, not the one in its place now.
            rested.stop();
            place.take();
        }
    }

    // Where the reader is, as times: other rows are shown from the same times
    // on. Kept while there are none, as new content empties the table first.
    QtObject {
        id: place

        // Of the current row and of the first one in view, which a wheel moves
        // alone. Not a number before there are rows.
        property real currentTime: NaN
        property real topTime: NaN
        property bool currentInView: true

        function keep() {
            if (list.count === 0)
                return;
            const top = list.contentY - list.originY;
            const currentTop = list.currentIndex * Tokens.tableRowHeight;
            place.currentTime = values.timeAt(list.currentIndex);
            place.topTime = values.timeAt(Math.ceil(top / Tokens.tableRowHeight));
            place.currentInView = currentTop >= top && currentTop + Tokens.tableRowHeight <= top + list.height;
        }

        function take() {
            if (list.count === 0)
                return;
            list.currentIndex = values.rowFrom(place.currentTime);
            list.positionViewAtIndex(values.rowFrom(place.topTime), ListView.Beginning);
            if (place.currentInView)
                list.positionViewAtIndex(list.currentIndex, ListView.Contain);
        }
    }

    // A held key is read out where it ends: after ChartSurface::announce_time.
    Timer {
        id: rested

        objectName: "rowRested"
        interval: 150
        onTriggered: {
            const row = list.currentItem as SampleRow;
            if (table.activeFocus && row)
                table.Accessible.announce(row.spoken);
        }
    }

    component Cell: NumberLabel {
        width: table.columnWidth
        rightPadding: Tokens.space3
        horizontalAlignment: Text.AlignRight
        elide: Text.ElideRight
        // The row says all of itself.
        Accessible.ignored: true
    }

    component SampleRow: Item {
        id: row

        required property int index
        required property string timeText
        required property list<chartTableCell> cells
        required property string spoken
        readonly property bool current: ListView.isCurrentItem && table.activeFocus

        objectName: `tableRow${row.index}`
        width: list.contentWidth
        height: Tokens.tableRowHeight
        Accessible.role: Accessible.ListItem
        Accessible.name: row.spoken
        Accessible.selected: row.current

        RowBackground {
            anchors.fill: parent
            // Room for its ring, which the list would cut off.
            anchors.margins: Tokens.focusRingWidth
            anchors.rightMargin: Tokens.focusRingWidth + scrollMark.implicitWidth
            highlighted: row.current
            ringShown: row.current && QuietFocus.isRinged(table)
        }

        NumberLabel {
            objectName: "tableTime"
            x: Tokens.space3
            anchors.verticalCenter: parent.verticalCenter
            text: row.timeText
            color: Tokens.textSecondary
            Accessible.ignored: true
        }

        Repeater {
            // Not the cells: it would make them all anew with each other window.
            model: table.columnCount

            delegate: Cell {
                required property int index
                // Read once, as each read makes the list anew. The columns and
                // the cells do not change at once.
                readonly property chartTableCell cell: row.cells[index] ?? table.noCell
                readonly property bool isValue: cell.valueState === ReadoutListModel.Value

                objectName: `tableCell${index}`
                x: Tokens.tableTimeWidth + index * table.columnWidth
                // No anchor: a cell loses its parent before it goes.
                y: (Tokens.tableRowHeight - height) / 2
                text: cell.text
                color: isValue ? Tokens.textPrimary : Tokens.textSecondary
            }
        }

        TapHandler {
            onTapped: {
                table.moveTo(row.index);
                QuietFocus.give(table, Qt.MouseFocusReason);
            }
        }
    }

    Item {
        id: head

        width: parent.width
        height: Tokens.tableHeadHeight
        clip: true

        TextLabel {
            x: Tokens.space3 - list.contentX
            anchors.bottom: parent.bottom
            anchors.bottomMargin: Tokens.space2
            text: qsTr("Time")
            color: Tokens.textSecondary
            font.pixelSize: Tokens.captionSize
            Accessible.ignored: true
        }

        Repeater {
            model: values.columns

            delegate: Column {
                id: column

                required property int index
                required property chartTableColumn modelData

                objectName: `tableColumn${column.index}`
                x: Tokens.tableTimeWidth + column.index * table.columnWidth - list.contentX
                width: table.columnWidth
                y: Tokens.tableHeadHeight - height - Tokens.space2

                Item {
                    width: parent.width
                    height: label.implicitHeight

                    SeriesMark {
                        anchors.right: label.left
                        anchors.rightMargin: Tokens.space2
                        anchors.verticalCenter: parent.verticalCenter
                        swatch: column.modelData.swatch
                        letter: column.modelData.letter
                        predicted: column.modelData.predicted
                    }

                    TextLabel {
                        id: label

                        objectName: "columnLabel"
                        anchors.right: parent.right
                        anchors.rightMargin: Tokens.space3
                        width: Math.min(implicitWidth, parent.width - 2 * Tokens.space3 - Tokens.space5)
                        text: column.modelData.label
                        font.weight: Tokens.weightSemiBold
                        elide: Text.ElideRight
                        Accessible.ignored: true
                    }
                }

                Cell {
                    objectName: "columnUnit"
                    text: column.modelData.unit
                    color: Tokens.textSecondary
                    font.pixelSize: Tokens.captionSize
                }
            }
        }

        Rectangle {
            anchors.bottom: parent.bottom
            width: parent.width
            height: Tokens.outlineWidth
            color: Tokens.divider
        }
    }

    ListView {
        id: list

        objectName: "tableList"
        anchors.top: head.bottom
        anchors.bottom: parent.bottom
        width: parent.width
        contentWidth: Math.max(list.width, table.columnsWidth + scrollMark.implicitWidth)
        flickableDirection: Flickable.AutoFlickIfNeeded
        boundsBehavior: Flickable.StopAtBounds
        clip: true
        reuseItems: true
        // Each row out of view would follow every move of the window, too.
        cacheBuffer: 0
        highlightFollowsCurrentItem: false
        model: values
        delegate: SampleRow {}

        T.ScrollIndicator.vertical: ScrollMark {
            id: scrollMark

            objectName: "tableScrollIndicator"
        }
    }

    TextLabel {
        objectName: "tableNothingShown"
        anchors.centerIn: list
        visible: values.emptyText !== ""
        text: values.emptyText
        color: Tokens.textSecondary
        font.pixelSize: Tokens.captionSize
    }

    // Without a row to stand on, the ring is the table's.
    FocusRing {
        visible: list.count === 0 && QuietFocus.isRinged(table)
        radius: Tokens.radiusSmall
    }
}
