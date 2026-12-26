// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import MetOceanViewer.Design

// A chart in the card beside the map, the selected station's or the compared
// ones': Enter asks for the expanded one.
ChartView {
    id: view

    // The expanded chart is wanted.
    signal expandRequested

    // A press may have given the chart the focus without its ring: the keyboard
    // has it now, here and in the expanded chart. With Ctrl, Alt or Meta, Enter
    // is a shortcut's.
    function expandByKey(modifiers: int): bool {
        if ((modifiers & ~Qt.KeypadModifier) !== 0)
            return false;
        QuietFocus.give(view, Qt.ShortcutFocusReason);
        view.expandRequested();
        return true;
    }

    Keys.onReturnPressed: event => {
        event.accepted = view.expandByKey(event.modifiers);
    }
    Keys.onEnterPressed: event => {
        event.accepted = view.expandByKey(event.modifiers);
    }
}
