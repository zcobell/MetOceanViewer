// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma Singleton

import QtQml

// Whether a dialog is open in the window (docs/gui-design.md §6.4). Every
// ModalHost counts itself here while it shows, so what has to wait for a dialog
// (the macOS menu bar, MacMenuBar.qml) waits for each one, and nobody keeps a
// list of them.
QtObject {
    id: dialogs

    readonly property bool anyOpen: dialogs.count > 0
    // How many show. ModalHost alone writes it.
    property int count: 0
}
