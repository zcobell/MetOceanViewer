// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick

// A DateField for a date alone, typed as text or chosen on a calendar: the
// picture at its end is a button that opens a MonthCalendar under the field, or
// over it where there is more room.
//
//     CalendarField {
//         Accessible.name: qsTr("Date of the start of the run, UTC")
//         text: options.startDate
//         onTextEdited: options.startDate = text
//         onCalendarRequested: toggleCalendar(options.startDay(), options.today())
//         onPicked: day => options.startDate = options.dayText(day)
//     }
//
// Its user reads and writes the text, and so gives the calendar the day in it
// (`calendarRequested`) and takes the one chosen (`picked`): days are numbers,
// as MonthCalendar has them, and none is undefined. The calendar then opens at
// today's month, with no day marked. Every day can be chosen, as every one can
// be typed.
//
// The button is a tab stop after the text. Opened, the calendar has the focus on
// its days. A day chosen, Escape and a press elsewhere close it, and the focus
// goes back to the button, unless the press gave it to another control.
DateField {
    id: control

    // The window's height, which says where there is room for the calendar.
    readonly property real windowHeight: Window.height

    // The button wants the calendar opened, or closed again: for
    // toggleCalendar(), with the day in the field and today.
    signal calendarRequested
    // The user chose `day`.
    signal picked(int day)

    function toggleCalendar(day: var, today: int) {
        if (popover.visible) {
            popover.close();
            return;
        }
        calendar.today = today;
        calendar.rangeStart = day;
        calendar.rangeEnd = day;
        calendar.highlight(day ?? today);
        popover.open();
    }

    // The button stands where the picture is.
    glyph: ""
    rightPadding: button.width + 2 * button.anchors.rightMargin

    IconButton {
        id: button

        objectName: "calendarButton"
        anchors.right: parent.right
        anchors.rightMargin: (control.height - button.height) / 2
        anchors.verticalCenter: parent.verticalCenter
        // Inside the field's outline and its focus ring.
        implicitWidth: Tokens.controlHeight - 6
        implicitHeight: button.implicitWidth
        glyph: Icons.calendar_today
        text: qsTr("Open the calendar")
        // Of which field it is.
        Accessible.description: control.Accessible.name
        onRequested: control.calendarRequested()

        // Not the text's cursor, which the field has.
        HoverHandler {
            cursorShape: Qt.ArrowCursor
        }

        Popover {
            id: popover

            // Under the field, else over it: where there is room, or more of it.
            property bool below: true

            objectName: "calendarPopover"
            x: control.width - button.x - popover.width
            y: (popover.below ? control.height + Tokens.space1 : -Tokens.space1 - popover.height) - button.y

            onAboutToShow: {
                const top = control.mapToItem(null, 0, 0).y;
                const under = control.windowHeight - top - control.height;
                const needed = popover.implicitHeight + Tokens.space1 + popover.margins;
                popover.below = under >= needed || under >= top;
            }
            onOpened: calendar.focusDays(popover.byKeyboard ? Qt.TabFocusReason : Qt.PopupFocusReason)

            contentItem: MonthCalendar {
                id: calendar

                today: 0
                latestDay: undefined
                onPicked: day => {
                    control.picked(day);
                    popover.close();
                }
            }
        }
    }

    // A press on another control closes the calendar and gives that one the
    // focus, before the calendar has gone and would give it back.
    Connections {
        target: control.Window.window
        enabled: popover.visible

        function onActiveFocusItemChanged() {
            const item = control.Window.activeFocusItem;
            popover.returnsFocus = !item?.activeFocusOnTab || item === button || ItemTree.encloses(popover.contentItem, item);
        }
    }
}
