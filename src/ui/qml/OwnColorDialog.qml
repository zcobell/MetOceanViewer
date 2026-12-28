// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick.Dialogs as Dialogs

// Any color for a project layer (docs/phase6-design.md §2.1): the platform's
// color dialog where there is one, Qt's own otherwise. Opaque: a ring that
// shows the map through it is hard to find.
Dialogs.ColorDialog {
    id: chooser

    // The user chose `color`, "#rrggbb".
    signal chosen(string color)

    title: qsTr("Layer color")

    // A color with an alpha is "#aarrggbb".
    onAccepted: chooser.chosen("#" + chooser.selectedColor.toString().slice(-6))
}
