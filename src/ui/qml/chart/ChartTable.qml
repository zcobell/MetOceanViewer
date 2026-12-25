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
// which is read out once the key has rested; ← → scroll columns that do not
// fit. Other times start at their first row; a series shown or hidden leaves the
// rows where they are when it brings or takes no time of its own.
Item {
    id: table

    required property Chart chart

    readonly property real columnsWidth: Tokens.tableTimeWidth + values.columns.length * Tokens.tableColumnWidth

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
        list.contentX = Math.max(0, Math.min(list.contentX + by * Tokens.tableColumnWidth, list.contentWidth - list.width));
    }

    focusPolicy: Qt.TabFocus
    Keys.onPressed: event => {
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
        event.accepted = false;
    }

    Accessible.role: Accessible.List
    Accessible.focusable: true

    ChartTableModel {
        id: values

        chart: table.chart
        // Other times: from the first row.
        onModelReset: {
            list.currentIndex = 0;
            Qt.callLater(list.positionViewAtBeginning);
        }
    }

    // A held key is read out where it ends.
    Timer {
        id: rested

        interval: 150
        onTriggered: {
            const row = list.currentItem as SampleRow;
            if (table.activeFocus && row)
                table.Accessible.announce(row.spoken);
        }
    }

    component Cell: NumberLabel {
        width: Tokens.tableColumnWidth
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
        width: Math.max(list.width, table.columnsWidth)
        height: Tokens.tableRowHeight
        Accessible.role: Accessible.ListItem
        Accessible.name: row.spoken
        Accessible.selected: row.current

        RowBackground {
            anchors.fill: parent
            // Room for its ring, which the list would cut off.
            anchors.margins: Tokens.focusRingWidth
            anchors.rightMargin: Tokens.focusRingWidth + Tokens.scrollIndicatorWidth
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
            model: row.cells

            delegate: Cell {
                required property int index
                required property chartTableCell modelData
                readonly property bool isValue: modelData.valueState === ReadoutListModel.Value

                objectName: `tableCell${index}`
                x: Tokens.tableTimeWidth + index * Tokens.tableColumnWidth
                // No anchor: a cell loses its parent before it goes.
                y: (Tokens.tableRowHeight - height) / 2
                text: modelData.text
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
                x: Tokens.tableTimeWidth + column.index * Tokens.tableColumnWidth - list.contentX
                width: Tokens.tableColumnWidth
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
        contentWidth: Math.max(list.width, table.columnsWidth)
        flickableDirection: Flickable.AutoFlickIfNeeded
        boundsBehavior: Flickable.StopAtBounds
        clip: true
        reuseItems: true
        highlightFollowsCurrentItem: false
        model: values
        delegate: SampleRow {}

        T.ScrollIndicator.vertical: T.ScrollIndicator {
            objectName: "tableScrollIndicator"
            implicitWidth: Tokens.scrollIndicatorWidth
            padding: 0
            minimumSize: 0.05
            visible: list.contentHeight > list.height
            Accessible.ignored: true

            contentItem: Rectangle {
                implicitWidth: Tokens.scrollIndicatorWidth
                implicitHeight: Tokens.scrollIndicatorWidth
                radius: width / 2
                color: Tokens.textTertiary
            }
        }
    }

    TextLabel {
        objectName: "tableNothingShown"
        anchors.centerIn: list
        visible: values.ready && list.count === 0
        text: values.columns.length === 0 ? qsTr("Every series is hidden") : qsTr("No values here")
        color: Tokens.textSecondary
        font.pixelSize: Tokens.captionSize
    }

    // Without a row to stand on, the ring is the table's.
    FocusRing {
        visible: list.count === 0 && QuietFocus.isRinged(table)
        radius: Tokens.radiusSmall
    }
}
