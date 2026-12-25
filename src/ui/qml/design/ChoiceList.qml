// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import QtQuick.Templates as T

// A choice of one among options that need a line of explanation, stacked
// (docs/gui-design.md §6.4). To screen readers a group of radio buttons, named
// by its Accessible.name, which it needs. For options a word can tell apart
// use a SegmentedControl; for a long list, a PickerField.
//
//     ChoiceList {
//         Accessible.name: qsTr("Format")
//         currentIndex: export.format
//         onActivated: index => export.format = index
//         ChoiceRow { glyph: Icons.table; text: qsTr("CSV"); caption: qsTr("One row per sample") }
//         ChoiceRow { ...; enabled: why === ""; caption: why === "" ? what : why }
//     }
//
// It shows currentIndex and never sets it: the user's choice (a click, Space,
// Enter, an arrow) is `activated`, and its owner's to take.
//
// Its rows are declared directly in it, or by a Repeater there: a ChoiceRow
// looks for its list there, and one inside another item chooses nothing.
//
// The list is one tab stop, its current row; the arrow keys choose the previous
// or next enabled row, wrapping around, as a ChoiceBar's do. A disabled current row takes no focus,
// so while another row is enabled, make that one current. Give the list its
// width: the captions wrap in it, and its height follows.
//
// Not a ChoiceBar, as the other choice groups are: its T.TabBar centers members
// of unequal height on one line.
FocusScope {
    id: control

    property int currentIndex: 0
    default property alias content: column.data

    // The rows, top to bottom (`content` holds their Repeater too).
    readonly property var rows: Array.from(column.children).filter(child => child instanceof T.AbstractButton)
    readonly property int count: control.rows.length

    signal activated(int index)

    function itemAt(index: int): Item {
        return control.rows[index] ?? null;
    }

    // Chooses the row `step` enabled rows on (-1 or 1), focus first.
    function move(step: int) {
        const index = ChoiceOrder.next(control, step);
        if (index < 0)
            return;
        // Keyboard focus, so the ring shows.
        control.itemAt(index).forceActiveFocus(Qt.TabFocusReason);
        control.activated(index);
    }

    implicitWidth: column.implicitWidth
    implicitHeight: column.implicitHeight
    opacity: control.enabled ? 1 : Tokens.disabledOpacity

    Accessible.role: Accessible.Grouping

    // The focus follows the current row, as in any radio group: when
    // currentIndex is set, and when the list itself is given the focus.
    onCurrentIndexChanged: control.focusCurrent()
    onActiveFocusChanged: control.focusCurrent()

    function focusCurrent() {
        const current = control.itemAt(control.currentIndex);
        if (current && control.activeFocus && !current.activeFocus)
            current.forceActiveFocus(Qt.OtherFocusReason);
    }

    Keys.onLeftPressed: control.move(control.LayoutMirroring.enabled ? 1 : -1)
    Keys.onRightPressed: control.move(control.LayoutMirroring.enabled ? -1 : 1)
    Keys.onUpPressed: control.move(-1)
    Keys.onDownPressed: control.move(1)

    Column {
        id: column

        width: control.width
        spacing: Tokens.space1
    }
}
