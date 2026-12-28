// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQuick
import MetOceanViewer.Design

// The compared stations (docs/chart-design.md §7.3): a CompareMemberRow each,
// in the order of their letters. Five and more stand in two columns, each row
// shorter. One Tab stop, a list to screen readers; the current row holds the
// focus inside it and shows the focus ring while the keyboard brought it.
//
// Keys: ↑ ↓ move, in two columns ← → too; Home and End; Space shows or hides
// the station's line; Delete or Backspace takes the station out; Enter
// highlights it, or no station; Ctrl Enter opens its Details. Tab goes on to the
// current row's Retry, Cancel or "Show its days". The list says them to a screen
// reader; for others they are in Help's shortcuts.
FocusScope {
    id: members

    required property ComparePanel panel
    // The keyboard's current row.
    property int currentIndex: 0
    // The focus came from a click: no ring.
    property bool pointerFocus: false
    readonly property int columns: members.panel.count >= 5 ? 2 : 1

    // Gives the list the focus, on the current row.
    function take(byKeyboard: bool) {
        members.pointerFocus = !byKeyboard;
        repeater.itemAt(members.currentIndex)?.forceActiveFocus(byKeyboard ? Qt.TabFocusReason : Qt.OtherFocusReason);
    }

    function moveTo(index: int) {
        if (index < 0 || index >= repeater.count)
            return;
        members.currentIndex = index;
        members.take(true);
    }

    // The row under the current one; from the last but one of two columns, where
    // there is none under it, the last.
    function below(): int {
        const next = members.currentIndex + members.columns;
        const last = repeater.count - 1;
        const lastLine = Math.floor(members.currentIndex / members.columns) === Math.floor(last / members.columns);
        return next > last && !lastLine ? last : next;
    }

    // Takes out the current row's station. The next row is current then, or the
    // last; with none left the focus goes back to what is before the list.
    function removeCurrent() {
        if (repeater.count === 1)
            members.nextItemInFocusChain(false)?.forceActiveFocus(Qt.BacktabFocusReason);
        (repeater.itemAt(members.currentIndex) as CompareMemberRow)?.remove();
    }

    implicitHeight: grid.implicitHeight
    activeFocusOnTab: repeater.count > 0

    Accessible.role: Accessible.List
    Accessible.name: qsTr("Compared stations")
    Accessible.description: qsTr("Arrow keys move. Space shows or hides the line, Enter highlights it, %1 opens the station's Details, Delete removes the station.").arg(Qt.platform.os === "osx" ? qsTr("Command Enter") : qsTr("Ctrl Enter"))

    onActiveFocusChanged: {
        if (!members.activeFocus)
            members.pointerFocus = false;
    }

    Keys.onPressed: event => {
        const twoColumns = members.columns === 2;
        event.accepted = true;
        switch (event.key) {
        case Qt.Key_Up:
            members.moveTo(members.currentIndex - members.columns);
            return;
        case Qt.Key_Down:
            members.moveTo(members.below());
            return;
        case Qt.Key_Left:
        case Qt.Key_Right:
            if (twoColumns)
                members.moveTo(members.currentIndex + (event.key === Qt.Key_Right ? 1 : -1));
            else
                event.accepted = false;
            return;
        case Qt.Key_Home:
            members.moveTo(0);
            return;
        case Qt.Key_End:
            members.moveTo(repeater.count - 1);
            return;
        }
        // A key held down does the rest once.
        if (event.isAutoRepeat)
            return;
        members.pointerFocus = false;
        switch (event.key) {
        case Qt.Key_Space:
            {
                const row = repeater.itemAt(members.currentIndex) as CompareMemberRow;
                members.panel.setShown(members.currentIndex, !row.shown);
                break;
            }
        case Qt.Key_Delete:
        case Qt.Key_Backspace:
            members.removeCurrent();
            break;
        case Qt.Key_Return:
        case Qt.Key_Enter:
            if (event.modifiers & Qt.ControlModifier)
                members.panel.openDetails(members.currentIndex);
            else
                members.panel.toggleHighlight(members.currentIndex);
            break;
        default:
            event.accepted = false;
        }
    }

    // A row that goes had the focus, or a button in it had.
    property bool focusLost: false

    // The current row follows the rows that come and go before it. A station
    // that joins while the list has not the focus is current: it is where the
    // user looks.
    Connections {
        target: members.panel

        function onRowsInserted(parent: var, first: int, last: int) {
            if (!members.activeFocus)
                members.currentIndex = first;
            else if (members.currentIndex >= first)
                members.currentIndex += 1;
        }

        // Before the row goes: its item takes the focus along.
        function onRowsAboutToBeRemoved(parent: var, first: int, last: int) {
            members.focusLost = members.activeFocus;
            const next = members.currentIndex > first ? members.currentIndex - 1 : members.currentIndex;
            members.currentIndex = Math.max(0, Math.min(next, repeater.count - 2));
        }
    }

    Grid {
        id: grid

        width: members.width
        columns: members.columns
        spacing: members.columns === 2 ? Tokens.space2 : 0

        Repeater {
            id: repeater

            model: members.panel
            // The rows are the model's again.
            onCountChanged: {
                if (members.focusLost) {
                    members.focusLost = false;
                    members.take(!members.pointerFocus);
                }
            }

            delegate: CompareMemberRow {
                id: row

                width: (grid.width - (members.columns - 1) * grid.spacing) / members.columns
                panel: members.panel
                compact: members.columns === 2
                current: row.index === members.currentIndex
                focus: row.current
                pointerFocus: members.pointerFocus
                onActivated: {
                    members.currentIndex = row.index;
                    members.take(false);
                }
                onButtonGone: byKeyboard => {
                    members.currentIndex = row.index;
                    members.take(byKeyboard);
                }
            }
        }
    }
}
