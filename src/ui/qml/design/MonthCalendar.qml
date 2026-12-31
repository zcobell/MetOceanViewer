// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Templates as T

// A month of days to pick one from, built on
// QtQuick.Templates (Qt's MonthGrid is a QtQuick.Controls type, which the
// design module does not import). Days are numbers, days since
// 1970-01-01 on the calendar of the zone the times are shown in; those
// before it are negative, so "no day" is undefined, never a number. The
// machine's time zone plays no part: a JavaScript Date only turns a number
// into its date and back, in UTC, or carries a date to the locale's text.
//
//     MonthCalendar {
//         today: popover.today   // read again each time it is shown
//         earliestDay: popover.earliestDay
//         latestDay: popover.latestDay
//         earliestReason: query.historyNote
//         futureReason: query.futureNote
//         rangeStart: fromDay; rangeEnd: toDay
//         onPicked: day => ...
//     }
//
// Days after `latestDay` are disabled, and so are days before `earliestDay`
// (unless these are undefined), each with its reason, which screen readers hear
// as the day's description and which shows under the grid while such a
// day is hovered or has the keyboard's highlight. The days from
// `rangeStart` to `rangeEnd` are shaded, their ends filled with the
// accent.
//
// The buttons that turn it by a year and by a month come first in the tab
// order, and go on turning while they are held down: a model run can be
// decades back. Then the grid, one tab stop, in the month they turned to: the
// arrows move the highlighted day by a day or a week, Page Up and Page Down by
// a month, with Shift by a year, Home and End to the week's first and last day,
// and Space or Enter picks it. Screen readers hear the grid as the highlighted
// day, its full date.
T.Control {
    id: control

    // Today, marked.
    required property int today
    // The last day that can be picked, today unless set; undefined for none.
    property var latestDay: control.today
    // The first day that can be picked, or undefined for none.
    property var earliestDay: undefined
    // Why the days before earliestDay are off.
    property string earliestReason: ""
    // Why the days after latestDay are off.
    property string futureReason: qsTr("After today")
    // The first and last day of the range shaded; undefined for none.
    property var rangeStart: undefined
    property var rangeEnd: undefined

    // The month shown: its year, and its month from 0 (January).
    property int shownYear: control.civil(control.today).year
    property int shownMonth: control.civil(control.today).month
    // The day the keyboard is on.
    property int highlightedDay: control.today

    // The user picked `day`.
    signal picked(int day)

    readonly property int firstOfMonth: control.dayOf(control.shownYear, control.shownMonth, 1)
    readonly property int leadingBlanks: control.civil(control.firstOfMonth).weekday
    readonly property int daysInMonth: control.dayOf(control.shownYear, control.shownMonth + 1, 1) - control.firstOfMonth
    readonly property int cellSize: Tokens.controlHeight
    // The disabled day hovered or highlighted, whose reason shows;
    // undefined for none.
    property var explainedDay: undefined

    // The calendar date of `day`: year, month from 0, date, weekday from
    // 0 (Sunday).
    function civil(day: int): var {
        const d = new Date(day * 86400000);
        return {
            year: d.getUTCFullYear(),
            month: d.getUTCMonth(),
            date: d.getUTCDate(),
            weekday: d.getUTCDay()
        };
    }
    // The day of a calendar date; months past 11 run into the next year.
    function dayOf(year: int, month: int, date: int): int {
        // Not Date.UTC, which takes the years 0 to 99 for 1900 to 1999.
        return Math.floor(new Date(0).setUTCFullYear(year, month, date) / 86400000);
    }
    // Why `day` cannot be picked; empty when it can.
    function reasonOff(day: int): string {
        if (control.latestDay !== undefined && day > control.latestDay)
            return control.futureReason;
        if (control.earliestDay !== undefined && day < control.earliestDay)
            return control.earliestReason;
        return "";
    }
    // `day` written in full, in the user's locale.
    function fullName(day: int): string {
        const c = control.civil(day);
        const noon = new Date(2000, 0, 1, 12);
        noon.setFullYear(c.year, c.month, c.date);
        return noon.toLocaleDateString(Qt.locale(), Locale.LongFormat);
    }
    // Shows the month of `day`.
    function showMonthOf(day: int) {
        const c = control.civil(day);
        control.shownYear = c.year;
        control.shownMonth = c.month;
    }
    function shiftMonth(step: int) {
        const month = control.shownMonth + step;
        control.shownYear += Math.floor(month / 12);
        control.shownMonth = ((month % 12) + 12) % 12;
    }
    // Moves the highlight to `day`, showing its month.
    function highlight(day: int) {
        control.highlightedDay = day;
        control.showMonthOf(day);
        control.explainedDay = control.reasonOff(day) === "" ? undefined : day;
    }
    // The highlighted day's date in another month, or that month's last.
    function sameDateIn(year: int, month: int): int {
        const first = control.dayOf(year, month, 1);
        const last = control.dayOf(year, month + 1, 1) - 1;
        return Math.min(first + control.civil(control.highlightedDay).date - 1, last);
    }
    // Moves the highlight by `step` months.
    function highlightMonth(step: int) {
        const c = control.civil(control.highlightedDay);
        control.highlight(control.sameDateIn(c.year, c.month + step));
    }
    // Gives the grid the focus, for `reason`.
    function focusDays(reason: int) {
        grid.forceActiveFocus(reason);
    }
    function pick(day: int) {
        if (control.reasonOff(day) !== "") {
            control.explainedDay = day;
            return;
        }
        control.highlightedDay = day;
        control.picked(day);
    }

    implicitWidth: 7 * control.cellSize + control.leftPadding + control.rightPadding
    implicitHeight: control.implicitContentHeight + control.topPadding + control.bottomPadding
    padding: 0
    focusPolicy: Qt.NoFocus

    component TurnButton: IconButton {
        // Four of them leave room for the longest month's name.
        implicitWidth: Tokens.controlHeight - 6
        autoRepeat: true
    }

    contentItem: Column {
        spacing: Tokens.space1

        // The month's name and the buttons that turn it.
        Item {
            width: parent.width
            height: Tokens.controlHeight

            TextLabel {
                objectName: "calendarTitle"
                anchors.left: parent.left
                anchors.leftMargin: Tokens.space1
                anchors.right: turners.left
                anchors.verticalCenter: parent.verticalCenter
                text: `${Qt.locale().standaloneMonthName(control.shownMonth, Locale.LongFormat)} ${control.shownYear}`
                font.weight: Tokens.weightSemiBold
                Accessible.role: Accessible.Heading
            }

            Row {
                id: turners

                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter

                TurnButton {
                    objectName: "calendarPreviousYear"
                    glyph: Icons.keyboard_double_arrow_left
                    text: qsTr("Previous year")
                    onClicked: control.shiftMonth(-12)
                }

                TurnButton {
                    objectName: "calendarPrevious"
                    glyph: Icons.chevron_left
                    text: qsTr("Previous month")
                    onClicked: control.shiftMonth(-1)
                }

                TurnButton {
                    objectName: "calendarNext"
                    glyph: Icons.chevron_right
                    text: qsTr("Next month")
                    onClicked: control.shiftMonth(1)
                }

                TurnButton {
                    objectName: "calendarNextYear"
                    glyph: Icons.keyboard_double_arrow_right
                    text: qsTr("Next year")
                    onClicked: control.shiftMonth(12)
                }
            }
        }

        // The weekdays' initials, Sunday first.
        Row {
            Repeater {
                model: 7

                TextLabel {
                    required property int index

                    width: control.cellSize
                    horizontalAlignment: Text.AlignHCenter
                    text: Qt.locale().standaloneDayName(index, Locale.NarrowFormat)
                    color: Tokens.textTertiary
                    font.pixelSize: Tokens.captionSize
                    Accessible.ignored: true
                }
            }
        }

        // The days: six weeks of cells, a cell for each day of the month.
        T.Control {
            id: grid

            objectName: "calendarGrid"
            implicitWidth: 7 * control.cellSize
            implicitHeight: 6 * control.cellSize
            focusPolicy: Qt.StrongFocus
            Accessible.role: Accessible.Table
            Accessible.name: control.fullName(control.highlightedDay)
            Accessible.description: control.reasonOff(control.highlightedDay)

            onActiveFocusChanged: {
                if (grid.activeFocus)
                    control.highlight(control.sameDateIn(control.shownYear, control.shownMonth));
            }

            Keys.onPressed: event => {
                const day = control.highlightedDay;
                const weekday = control.civil(day).weekday;
                const months = event.modifiers & Qt.ShiftModifier ? 12 : 1;
                switch (event.key) {
                case Qt.Key_Left:
                    control.highlight(day - 1);
                    break;
                case Qt.Key_Right:
                    control.highlight(day + 1);
                    break;
                case Qt.Key_Up:
                    control.highlight(day - 7);
                    break;
                case Qt.Key_Down:
                    control.highlight(day + 7);
                    break;
                case Qt.Key_PageUp:
                    control.highlightMonth(-months);
                    break;
                case Qt.Key_PageDown:
                    control.highlightMonth(months);
                    break;
                case Qt.Key_Home:
                    control.highlight(day - weekday);
                    break;
                case Qt.Key_End:
                    control.highlight(day + 6 - weekday);
                    break;
                case Qt.Key_Space:
                case Qt.Key_Return:
                case Qt.Key_Enter:
                    control.pick(day);
                    break;
                default:
                    event.accepted = false;
                    return;
                }
                event.accepted = true;
                // The keyboard is in use now, whatever brought the focus here:
                // the ring shows where it is.
                grid.focusReason = Qt.TabFocusReason;
            }

            contentItem: Item {
                Repeater {
                    model: 42

                    T.AbstractButton {
                        id: cell

                        required property int index
                        readonly property int day: control.firstOfMonth - control.leadingBlanks + cell.index
                        readonly property bool inMonth: cell.index >= control.leadingBlanks && cell.index < control.leadingBlanks + control.daysInMonth
                        readonly property string reason: control.reasonOff(cell.day)
                        readonly property bool isEnd: cell.day === control.rangeStart || cell.day === control.rangeEnd
                        readonly property bool inRange: control.rangeStart !== undefined && control.rangeEnd !== undefined && control.rangeStart !== control.rangeEnd && cell.day >= control.rangeStart && cell.day <= control.rangeEnd
                        readonly property bool highlightedHere: grid.visualFocus && cell.day === control.highlightedDay

                        objectName: cell.inMonth ? `day${control.civil(cell.day).date}` : ""
                        x: (cell.index % 7) * control.cellSize
                        y: Math.floor(cell.index / 7) * control.cellSize
                        width: control.cellSize
                        height: control.cellSize
                        visible: cell.inMonth
                        // A day off keeps its hover, to show why.
                        enabled: cell.inMonth
                        focusPolicy: Qt.NoFocus
                        text: `${control.civil(cell.day).date}`
                        Accessible.role: Accessible.Button
                        Accessible.name: control.fullName(cell.day)
                        Accessible.description: cell.reason

                        onClicked: control.pick(cell.day)
                        onHoveredChanged: control.explainedDay = cell.hovered && cell.reason !== "" ? cell.day : (control.explainedDay === cell.day ? undefined : control.explainedDay)

                        contentItem: TextLabel {
                            horizontalAlignment: Text.AlignHCenter
                            verticalAlignment: Text.AlignVCenter
                            text: cell.text
                            color: cell.isEnd ? Tokens.textOnAccent : cell.reason !== "" ? Tokens.textTertiary : Tokens.textPrimary
                            opacity: cell.reason !== "" ? Tokens.disabledOpacity + 0.2 : 1
                            font.weight: cell.day === control.today || cell.isEnd ? Tokens.weightSemiBold : Tokens.weightRegular
                            Accessible.ignored: true
                        }

                        background: Item {
                            // The range's band.
                            Rectangle {
                                anchors.fill: parent
                                anchors.topMargin: 2
                                anchors.bottomMargin: 2
                                visible: cell.inRange
                                color: Tokens.accentSoft
                            }

                            Rectangle {
                                anchors.centerIn: parent
                                width: control.cellSize - 4
                                height: width
                                radius: width / 2
                                color: cell.isEnd ? Tokens.accent : cell.hovered && cell.reason === "" ? Tokens.surfaceHover : "transparent"
                                border.color: cell.day === control.today && !cell.isEnd ? Tokens.outlineControl : "transparent"
                                border.width: Tokens.outlineWidth

                                FocusRing {
                                    visible: cell.highlightedHere
                                    radius: parent.radius
                                }
                            }
                        }
                    }
                }
            }
        }

        // Why the day hovered or highlighted is off. It keeps its line while
        // there is nothing to say, unless no day can be off.
        TextLabel {
            objectName: "calendarReason"
            visible: control.earliestDay !== undefined || control.latestDay !== undefined
            width: parent.width
            height: implicitHeight
            text: control.explainedDay !== undefined ? control.reasonOff(control.explainedDay) : ""
            color: Tokens.textSecondary
            font.pixelSize: Tokens.captionSize
            wrapMode: Text.WordWrap
            Accessible.role: Accessible.StaticText
        }
    }
}
