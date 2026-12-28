// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQml

// A popup's place in OpenPopups: counted while `shown`, and no longer once it
// is destroyed, shown or not. A popup that is no Popover, Menu or picker's
// list has one too, if a press outside it closes it.
//
//     readonly property PopupCount openCount: PopupCount {
//         shown: control.visible
//     }
QtObject {
    id: entry

    required property bool shown
    property bool counted: false

    function count(shown: bool) {
        if (entry.counted === shown)
            return;
        entry.counted = shown;
        OpenPopups.count += shown ? 1 : -1;
    }

    onShownChanged: entry.count(entry.shown)
    Component.onCompleted: entry.count(entry.shown)
    Component.onDestruction: entry.count(false)
}
