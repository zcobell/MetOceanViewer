// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import QtQuick.Templates as T

// A row or a column of ChoiceButtons, exactly one of them current
// (internal to the design module): the base of SegmentedControl and Rail.
//
// It is a T.TabBar for its mechanics only: TabBar keeps `currentIndex` and
// the checked button in step, in C++, so a binding on currentIndex
// survives the user's choice, and it makes the first button current when
// none is. Each control sets its own role and look.
//
// The group is one tab stop, its current button (ChoiceButton). The arrow
// keys move to the previous or next enabled button, wrapping around, and
// make it current: Left and Up go back, Right and Down forward (Left and
// Right swap in a right-to-left layout). Focus moves first, then the
// current index (docs/gui-design.md §6.4, item 5). When currentIndex is
// set while the focus is in the bar, the focus follows it to the current
// button, as in any radio group.
//
// `activated(index)` is emitted for the user's choices only (a click,
// Space, Enter, an arrow), never when currentIndex is set: write the
// choice back to a model there, not in onCurrentIndexChanged, which also
// fires while the bar is built.
T.TabBar {
    id: control

    signal activated(int index)

    // Moves the current index `step` enabled buttons on (-1 or 1), focus
    // first.
    function move(step: int) {
        for (let offset = 1; offset < control.count; ++offset) {
            const index = (control.currentIndex + step * offset + offset * control.count) % control.count;
            const button = control.itemAt(index);
            if (button && button.enabled) {
                // Keyboard focus, so the ring shows.
                button.forceActiveFocus(Qt.TabFocusReason);
                control.setCurrentIndex(index);
                control.activated(index);
                return;
            }
        }
    }

    opacity: control.enabled ? 1 : Tokens.disabledOpacity

    onCurrentIndexChanged: {
        const current = control.currentItem;
        if (current && control.activeFocus && !current.activeFocus)
            current.forceActiveFocus(Qt.OtherFocusReason);
    }

    Keys.onLeftPressed: control.move(control.mirrored ? 1 : -1)
    Keys.onRightPressed: control.move(control.mirrored ? -1 : 1)
    Keys.onUpPressed: control.move(-1)
    Keys.onDownPressed: control.move(1)
}
