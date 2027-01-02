// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Templates as T
import MetOceanViewer.Design

// The table of all stations of a run (AllStationsTable): a row a gauge with its
// measures, or why it has none and the button that helps.
//
// The head is one tab stop: ← → move along its columns, and Space or Enter sorts
// by the one that has the focus, the other way round if it is sorted by it. The
// rows are another: ↑ ↓, Page Up, Page Down, Home and End move the current row,
// which is read out once the key has rested. Space selects its station, as a
// click does; Enter, or a double click, asks to see it, which takes the table
// away. The button of the current row is the next tab stop.
//
// The user stays at the station where they were when the rows are sorted anew.
Item {
    id: table

    required property AllStationsTable rows
    // Numbers are on their way: the rows that wait for them say so.
    required property bool comparing

    // A station was chosen, or the button beside its reason was pressed.
    signal selected(int row)
    signal showRequested(int row)
    signal wayOutRequested(int row)

    // The row that the keys are at, or that was pressed last; -1 for none.
    readonly property int currentRow: list.currentIndex
    // What is to say of its peak; empty for nothing.
    readonly property string currentNote: (list.currentItem as StationRow)?.note ?? ""

    readonly property list<string> names: [qsTr("Gauge"), qsTr("ID"), qsTr("Distance"), qsTr("n"), qsTr("Bias"), qsTr("RMSE"), qsTr("R²"), qsTr("Peak")]
    // For those who do not see that the numbers are below.
    readonly property list<string> spokenNames: [qsTr("gauge"), qsTr("ID"), qsTr("distance"), qsTr("matched times"), qsTr("bias"), qsTr("RMSE"), qsTr("R²"), qsTr("peak")]
    readonly property real fixedWidth: Tokens.stationsColumns.reduce((sum, width) => sum + width, 0)
    readonly property real rowWidth: table.width - scrollMark.implicitWidth
    readonly property bool showsId: table.rowWidth - Tokens.stationsIconWidth - table.fixedWidth >= Tokens.stationsNameMinWidth
    readonly property real nameWidth: table.rowWidth - Tokens.stationsIconWidth - table.fixedWidth + (table.showsId ? 0 : Tokens.stationsColumns[0])

    // Where column `column` starts, and how wide it is.
    function columnWidth(column: int): real {
        if (column === 0)
            return table.nameWidth;
        return column === 1 && !table.showsId ? 0 : Tokens.stationsColumns[column - 1];
    }
    function columnX(column: int): real {
        let x = Tokens.stationsIconWidth;
        for (let before = 0; before < column; ++before)
            x += table.columnWidth(before);
        return x;
    }

    // Gives the rows the focus.
    function takeFocus(reason: int) {
        QuietFocus.give(list, reason);
    }
    function moveTo(row: int) {
        if (list.count === 0)
            return;
        list.currentIndex = Math.max(0, Math.min(row, list.count - 1));
        list.positionViewAtIndex(list.currentIndex, ListView.Contain);
    }
    function step(by: int) {
        table.moveTo(list.currentIndex < 0 ? 0 : list.currentIndex + by);
        rested.restart();
    }
    function choose(row: int) {
        if (row >= 0)
            table.selected(row);
    }
    function show(row: int) {
        if (row >= 0)
            table.showRequested(row);
    }

    Connections {
        target: table.rows

        function onAboutToSort() {
            place.current = table.rows.placeAt(list.currentIndex);
        }
        function onSorted() {
            list.currentIndex = table.rows.rowOf(place.current);
        }
        function onModelReset() {
            list.currentIndex = -1;
            list.positionViewAtBeginning();
        }
    }
    QtObject {
        id: place

        property int current: -1
    }

    // A held key is read out where it ends.
    Timer {
        id: rested

        objectName: "rowRested"
        interval: 150
        onTriggered: {
            const row = list.currentItem as StationRow;
            if (list.activeFocus && row)
                list.Accessible.announce(row.sentence);
        }
    }

    component Cell: NumberLabel {
        required property int column

        x: table.columnX(column)
        width: table.columnWidth(column)
        anchors.verticalCenter: parent?.verticalCenter
        rightPadding: Tokens.space2
        horizontalAlignment: Text.AlignRight
        elide: Text.ElideRight
        // The row says all of itself.
        Accessible.ignored: true
    }

    component HeadCell: T.AbstractButton {
        id: cell

        required property int index
        required property string modelData
        readonly property bool isSorted: table.rows.sortColumn === cell.index

        objectName: `stationsHead${cell.index}`
        x: table.columnX(cell.index)
        width: table.columnWidth(cell.index)
        height: head.height
        visible: cell.width > 0
        text: cell.modelData
        focusPolicy: cell.index === head.focusColumn ? Qt.StrongFocus : Qt.ClickFocus
        Accessible.name: qsTr("Sort by %1").arg(table.spokenNames[cell.index])
        Accessible.description: !cell.isSorted ? "" : table.rows.descending ? qsTr("Sorted, largest first") : qsTr("Sorted, smallest first")
        onClicked: {
            table.rows.sortBy(cell.index);
            cell.Accessible.announce(cell.Accessible.description);
        }
        onActiveFocusChanged: {
            if (cell.activeFocus)
                head.focusColumn = cell.index;
        }
        Keys.onLeftPressed: head.moveFocus(-1)
        Keys.onRightPressed: head.moveFocus(1)
        Keys.onReturnPressed: event => {
            if (!event.isAutoRepeat)
                cell.click();
        }
        Keys.onEnterPressed: event => {
            if (!event.isAutoRepeat)
                cell.click();
        }

        contentItem: Item {
            TextLabel {
                id: name

                anchors.verticalCenter: parent.verticalCenter
                // The names stand over what they name: the first at the left.
                x: cell.index === 0 ? 0 : parent.width - width - Tokens.space2 - (cell.isSorted ? arrow.width + Tokens.space1 : 0)
                text: cell.text
                color: cell.isSorted ? Tokens.textPrimary : Tokens.textSecondary
                font.pixelSize: Tokens.captionSize
                font.weight: cell.isSorted ? Tokens.weightSemiBold : Tokens.weightRegular
                Accessible.ignored: true
            }
            Icon {
                id: arrow

                objectName: "sortArrow"
                anchors.verticalCenter: parent.verticalCenter
                x: cell.index === 0 ? name.width + Tokens.space1 : parent.width - width - Tokens.space2
                visible: cell.isSorted
                glyph: table.rows.descending ? Icons.arrow_downward : Icons.arrow_upward
                size: Tokens.captionSize + 2
            }
        }
        background: RowBackground {
            highlighted: cell.hovered
            ringShown: cell.visualFocus
        }
    }

    component StationRow: Item {
        id: row

        required property int index
        required property string gauge
        required property string stationId
        required property string token
        required property layerColor layerColor
        required property string distance
        required property bool waiting
        required property bool hasNumbers
        required property string matched
        required property string bias
        required property string rmse
        required property string rSquared
        required property string peak
        required property string peakTiming
        required property bool peakKnown
        required property string note
        required property string reason
        required property string wayOut
        required property string sentence

        readonly property bool isCurrent: ListView.isCurrentItem
        readonly property bool refused: !row.waiting && !row.hasNumbers
        readonly property var source: Tokens.sourceStyle(row.token, row.layerColor)

        objectName: `stationsRow${row.index}`
        width: ListView.view?.width ?? 0
        height: Tokens.stationsRowHeight
        Accessible.role: Accessible.ListItem
        Accessible.name: row.sentence
        Accessible.selected: row.isCurrent
        Accessible.onPressAction: table.choose(row.index)

        RowBackground {
            anchors.fill: parent
            anchors.bottomMargin: Tokens.outlineWidth
            anchors.rightMargin: scrollMark.implicitWidth
            highlighted: row.isCurrent || hover.hovered
            ringShown: row.isCurrent && QuietFocus.isRinged(list)
        }
        Rectangle {
            anchors.bottom: parent.bottom
            width: table.rowWidth
            height: Tokens.outlineWidth
            color: Tokens.divider
        }

        Icon {
            x: (Tokens.stationsIconWidth - width) / 2 - Tokens.space1
            anchors.verticalCenter: parent.verticalCenter
            glyph: row.refused ? Icons.info : row.source.glyph
            color: row.refused ? Tokens.textSecondary : row.source.color
        }
        TextLabel {
            x: table.columnX(0)
            width: table.nameWidth - Tokens.space2
            anchors.verticalCenter: parent.verticalCenter
            text: row.gauge
            font.weight: Tokens.weightMedium
            elide: Text.ElideRight
            Accessible.ignored: true
        }
        Cell {
            column: 1
            visible: table.showsId
            text: row.stationId
            color: Tokens.textSecondary
        }
        Cell {
            column: 2
            text: row.distance
            color: Tokens.textSecondary
        }
        Cell {
            column: 3
            text: row.matched
            color: Tokens.textSecondary
        }
        Cell {
            column: 4
            text: row.bias
            font.weight: Tokens.weightSemiBold
        }
        Cell {
            column: 5
            text: row.rmse
            font.weight: Tokens.weightSemiBold
        }
        Cell {
            column: 6
            text: row.rSquared
            font.weight: Tokens.weightSemiBold
        }
        Row {
            anchors.verticalCenter: parent.verticalCenter
            anchors.right: parent.right
            anchors.rightMargin: scrollMark.implicitWidth + Tokens.space2
            visible: row.hasNumbers

            NumberLabel {
                text: row.peak
                color: row.peakKnown ? Tokens.textPrimary : Tokens.textSecondary
                font.weight: row.peakKnown ? Tokens.weightSemiBold : Tokens.weightRegular
                Accessible.ignored: true
            }
            NumberLabel {
                anchors.verticalCenter: parent.verticalCenter
                visible: row.peakKnown
                text: ` · ${row.peakTiming}`
                color: Tokens.textSecondary
                font.pixelSize: Tokens.labelSize
                Accessible.ignored: true
            }
        }

        // In the place of the numbers.
        Row {
            id: why

            x: table.columnX(3) + Tokens.space5
            anchors.verticalCenter: parent.verticalCenter
            visible: row.refused || (row.waiting && table.comparing)
            spacing: Tokens.space1

            TextLabel {
                objectName: "stationReason"
                anchors.verticalCenter: parent.verticalCenter
                width: Math.min(Math.ceil(implicitWidth), table.rowWidth - why.x - (row.wayOut !== "" ? button.implicitWidth + why.spacing : 0))
                text: row.reason
                color: Tokens.textSecondary
                elide: Text.ElideRight
                Accessible.ignored: true
            }
            LinkButton {
                id: button

                objectName: "stationWayOut"
                visible: row.wayOut !== ""
                text: row.wayOut
                focusPolicy: row.isCurrent ? Qt.StrongFocus : Qt.ClickFocus
                Accessible.description: row.gauge
                onClicked: {
                    table.moveTo(row.index);
                    // The dialog that it opens gives the focus back to what had
                    // it, and what it does can take the button away.
                    table.takeFocus(button.focusReason);
                    table.wayOutRequested(row.index);
                }
            }
        }

        HoverHandler {
            id: hover
        }
        TapHandler {
            onTapped: {
                table.moveTo(row.index);
                QuietFocus.give(list, Qt.MouseFocusReason);
                table.choose(row.index);
            }
            onDoubleTapped: table.show(row.index)
        }
    }

    Item {
        id: head

        // The column that Tab goes to.
        property int focusColumn: table.rows.sortColumn

        function moveFocus(by: int) {
            let next = head.focusColumn + by;
            if (next === 1 && !table.showsId)
                next += by;
            if (next >= 0 && next < table.names.length)
                (cells.itemAt(next) as HeadCell).forceActiveFocus(Qt.TabFocusReason);
        }

        width: parent.width
        height: Tokens.controlHeight

        Repeater {
            id: cells

            model: table.names
            delegate: HeadCell {}
        }
        Rectangle {
            anchors.bottom: parent.bottom
            width: table.rowWidth
            height: Tokens.outlineWidth
            color: Tokens.divider
        }
    }

    ListView {
        id: list

        objectName: "stationsList"
        anchors.top: head.bottom
        anchors.bottom: parent.bottom
        width: parent.width
        boundsBehavior: Flickable.StopAtBounds
        clip: true
        reuseItems: true
        highlightFollowsCurrentItem: false
        currentIndex: -1
        // Keys moves it, with the row read out; not the view's own.
        keyNavigationEnabled: false
        focusPolicy: Qt.TabFocus
        activeFocusOnTab: true
        model: table.rows
        delegate: StationRow {}
        Accessible.role: Accessible.List
        Accessible.name: qsTr("Stations")
        Accessible.focusable: true

        onActiveFocusChanged: {
            if (list.activeFocus && list.currentIndex < 0 && QuietFocus.isRinged(list))
                table.moveTo(0);
        }

        // The Keyboard shortcuts dialog lists them (ShortcutsDialog): keep it in
        // step.
        Keys.onPressed: event => {
            // One with Ctrl, Alt or Meta is a shortcut's.
            if ((event.modifiers & ~(Qt.ShiftModifier | Qt.KeypadModifier)) !== 0) {
                event.accepted = false;
                return;
            }
            const page = Math.max(1, Math.floor(list.height / Tokens.stationsRowHeight) - 1);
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
            case Qt.Key_Space:
                if (!event.isAutoRepeat)
                    table.choose(list.currentIndex);
                return;
            case Qt.Key_Return:
            case Qt.Key_Enter:
                if (!event.isAutoRepeat)
                    table.show(list.currentIndex);
                return;
            }
            event.accepted = false;
        }

        T.ScrollIndicator.vertical: ScrollMark {
            id: scrollMark

            objectName: "stationsScrollIndicator"
        }
    }

    // Without a row to stand on, the ring is the table's.
    FocusRing {
        visible: list.currentIndex < 0 && QuietFocus.isRinged(list)
        radius: Tokens.radiusSmall
    }
}
