// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQuick

// The Data panel's network tree (docs/gui-design.md §6.6, decision 113): a
// NetworkTreeRow per row of the model, as one Tab stop, a tree to screen
// readers. The current row holds the focus inside it (so the side panel
// scrolls to it) and shows the focus ring while the keyboard brought it.
//
// Keys: ↑ ↓ move; → opens a group, or moves into an open one; ← closes a
// group, or moves to the parent; Enter opens or closes; Space shows or
// hides the row's types; Home and End; * opens the row's group and the
// groups beside it. A printable key is asked to go to the filter (typed);
// Esc clears the filter while there is one.
FocusScope {
    id: tree

    required property NetworkTreeListModel rows
    // The keyboard's current row.
    property int currentIndex: 0
    // The focus came from a click: no ring.
    property bool pointerFocus: false
    readonly property bool ringShown: tree.activeFocus && !tree.pointerFocus
    readonly property int count: repeater.count

    // A printable key the tree does not use: the filter's.
    signal typed(string text)

    // Moves the focus into the tree, on the first row the filter matches
    // while there is one; the ring shows.
    function enter() {
        const match = tree.rows.firstMatch();
        if (match >= 0)
            tree.currentIndex = match;
        tree.forceActiveFocus(Qt.TabFocusReason);
    }

    function current(): NetworkTreeRow {
        return repeater.itemAt(tree.currentIndex) as NetworkTreeRow;
    }

    function moveTo(index: int) {
        tree.currentIndex = Math.max(0, Math.min(index, repeater.count - 1));
    }

    // The text of a key press that types a character, not a control
    // character (Delete's is U+007F) nor a shortcut. AltGr types too:
    // Windows reports it as Ctrl+Alt.
    function typedText(event: KeyEvent): string {
        const ctrl = (event.modifiers & Qt.ControlModifier) !== 0;
        const alt = (event.modifiers & Qt.AltModifier) !== 0;
        const shortcut = ctrl !== alt || (event.modifiers & Qt.MetaModifier) !== 0;
        return !shortcut && /^[^\x00-\x20\x7f-\x9f]$/u.test(event.text) ? event.text : "";
    }

    implicitHeight: column.implicitHeight
    activeFocusOnTab: repeater.count > 0

    Accessible.role: Accessible.Tree
    Accessible.name: qsTr("Observation networks")

    onActiveFocusChanged: {
        if (!tree.activeFocus)
            tree.pointerFocus = false;
    }

    Keys.onPressed: event => {
        const row = tree.current();
        if (!row) {
            event.accepted = false;
            return;
        }
        tree.pointerFocus = false;
        event.accepted = true;
        switch (event.key) {
        case Qt.Key_Up:
            tree.moveTo(tree.currentIndex - 1);
            break;
        case Qt.Key_Down:
            tree.moveTo(tree.currentIndex + 1);
            break;
        case Qt.Key_Home:
            tree.moveTo(0);
            break;
        case Qt.Key_End:
            tree.moveTo(repeater.count - 1);
            break;
        case Qt.Key_Right:
            if (row.expandable && !row.expanded)
                row.open(true);
            else if (row.expanded)
                tree.moveTo(tree.currentIndex + 1);
            break;
        case Qt.Key_Left:
            if (row.expanded) {
                row.open(false);
            } else {
                const parentRow = tree.rows.parentRow(tree.currentIndex);
                if (parentRow >= 0)
                    tree.moveTo(parentRow);
            }
            break;
        case Qt.Key_Return:
        case Qt.Key_Enter:
            if (row.expandable)
                row.open(!row.expanded);
            break;
        case Qt.Key_Space:
            row.show(!row.allShown);
            break;
        case Qt.Key_Asterisk:
            tree.rows.expandSiblings(tree.currentIndex);
            break;
        case Qt.Key_Escape:
            if (tree.rows.filter !== "")
                tree.rows.filter = "";
            else
                event.accepted = false;
            break;
        default:
            if (tree.typedText(event) !== "")
                tree.typed(event.text);
            else
                event.accepted = false;
        }
    }

    // The current row follows the rows that come and go above it; when it
    // goes, the row before it (its parent, when a group closes) takes its
    // place. In a tree that was empty, the first row is current.
    Connections {
        target: tree.rows

        function onRowsInserted(parent: var, first: int, last: int) {
            const added = last - first + 1;
            if (tree.rows.rowCount() === added)
                tree.currentIndex = 0;
            else if (tree.currentIndex >= first)
                tree.currentIndex += added;
        }

        function onRowsRemoved(parent: var, first: int, last: int) {
            if (tree.currentIndex > last)
                tree.currentIndex -= last - first + 1;
            else if (tree.currentIndex >= first)
                tree.currentIndex = Math.max(0, first - 1);
        }
    }

    Column {
        id: column

        width: tree.width

        Repeater {
            id: repeater

            model: tree.rows

            delegate: NetworkTreeRow {
                id: delegate

                width: column.width
                rows: tree.rows
                current: delegate.index === tree.currentIndex
                focus: delegate.current
                ringShown: delegate.current && tree.ringShown
                onActivated: {
                    tree.currentIndex = delegate.index;
                    tree.pointerFocus = true;
                    tree.forceActiveFocus(Qt.MouseFocusReason);
                }
            }
        }
    }
}
