// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma Singleton

import QtQml

// Whether a popover or a menu is open in the window (docs/gui-design.md §6.4):
// a Popover, a Menu and a PickerField's list count themselves here while they
// show (PopupCount); a tooltip does not. A press outside them closes them, and
// the map asks here whether its press did that (MapPointerArea.qml): such a
// click on empty map does nothing more.
QtObject {
    id: popups

    readonly property bool anyOpen: popups.count > 0
    // How many show. PopupCount alone writes it.
    property int count: 0
}
