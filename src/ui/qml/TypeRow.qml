// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import MetOceanViewer.Design

// A station type's row of the Data tab, under its provider's: its name, its
// count in view and its switch. The count includes the type's stations
// while the switch is off: what switching it on would draw.
NetworkRow {
    id: row

    Toggle {
        id: typeSwitch

        objectName: "typeSwitch"
        Accessible.name: row.label
        Accessible.description: row.countText
        onToggled: row.show(typeSwitch.checked)

        // Not a plain binding, which a click would break.
        Binding {
            typeSwitch.checked: row.shown
        }
    }
}
